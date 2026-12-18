#include <dashboard/dashboard.hpp>
#include <dashboard/widgets/report.hpp>
#include <ftxui/component/loop.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/screen/terminal.hpp>
#include <future>
#include <iostream>
#include <mutex>
#include <unweave/run.hpp>

namespace {
using namespace dashboard;
Report report(const unweave::Progress& p, const std::string& map,
              const unweave::Run* run = nullptr) {
    Report r;
    r.scope = map.empty() ? "Discovery" : map.substr(map.rfind('/') + 1);
    r.activity = p.phase;
    r.workers = 1;
    r.levels = p.levels;
    r.actors = p.actors;
    r.instances = p.components;
    r.warnings = p.warnings;
    for (auto& s : r.stages)
        s.result = Result::unavailable;
    auto& a = r.stages[int(Page::assets)];
    constexpr std::array states{Result::running, Result::complete, Result::partial,
                                Result::cancelled, Result::failed};
    a.result = states[int(p.status)];
    a.elapsed = p.elapsed;
    a.phases = {{"Open", p.opening, ""}};
    if (map.empty()) {
        a.phases.push_back({"Discover", p.discovery, ""});
        r.counts = {{"Containers", style::grouped(p.containers)},
                    {"Packages", style::grouped(p.packages)},
                    {"Maps", style::grouped(p.maps)}};
    } else {
        a.phases.push_back({"Levels", p.traversal, ""});
        r.counts = {{"Levels", style::grouped(p.levels)},
                    {"Actors", style::grouped(p.actors)},
                    {"Components", style::grouped(p.components)},
                    {"Placements", style::grouped(p.placements)},
                    {"Source instances", style::grouped(p.instances)}};
    }
    a.diagnostic_summary = std::format("{} warnings", p.warnings);
    auto time = style::seconds(p.elapsed);
    if (run) {
        if (run->error) {
            r.errors = 1;
            a.events.push_back(
                {time, p.phase + ": " + run->error->message, true, p.phase == "Open" ? 1 : 2});
        }
        for (auto& l : run->scene.levels)
            for (auto& m : l.meshes)
                for (auto& issue : m.issues)
                    a.events.push_back(
                        {time, l.components[m.component].identity.path + ": " + issue, true, 2});
        for (auto& l : run->scene.levels)
            for (auto& issue : l.issues)
                a.events.push_back({time, l.world.path + ": " + issue, true, 2});
    }
    a.events.push_back(
        {time, p.phase + " · " + style::result_text(a.result), false, p.phase == "Open" ? 1 : 2});
    r.stages[0] = a;
    return r;
}
} // namespace
int main(int argc, char** argv) {
    using namespace ftxui;
    using namespace std::chrono_literals;
    auto request = unweave::arguments(argc, argv);
    if (!request) {
        std::cerr << request.error() << '\n';
        return 2;
    }
    dashboard::Dashboard app({{}, {}});
    auto& state = app.state;
    state.start = true;
    state.selected_map = request->world;
    auto screen = ScreenInteractive::Fullscreen();
    screen.ForceHandleCtrlC(false);
    auto root = Renderer([&] {
        auto [w, h] = Terminal::Size();
        return app.render({w, h});
    });
    root |= CatchEvent([&](Event event) {
        bool can_quit = state.mode == dashboard::Mode::browse || !app.layout.fits();
        if (event == Event::CtrlC || (can_quit && event == Event::Character("q"))) {
            screen.Exit();
            return true;
        }
        return app.handle(event);
    });
    std::mutex mutex;
    unweave::Progress snapshot;
    std::stop_source stop;
    std::future<unweave::Run> worker;
    Loop loop(&screen, root);
    auto refresh = std::chrono::steady_clock::now();
    auto started = refresh;
    while (!loop.HasQuitted()) {
        if (std::exchange(state.start, false) && !worker.valid()) {
            request->world = unweave::world_path(state.selected_map.ends_with(".umap")
                                                     ? "/Game/Maps/" + state.selected_map
                                                     : state.selected_map);
            stop = std::stop_source{};
            state.component = 0;
            state.show(dashboard::Page::overview);
            snapshot = {.phase = "Open"};
            refresh = std::chrono::steady_clock::now();
            started = refresh;
            worker = std::async(std::launch::async, [&] {
                return unweave::run(*request, stop.get_token(), [&](const auto& p) {
                    std::lock_guard lock(mutex);
                    snapshot = p;
                });
            });
        }
        if (!worker.valid()) {
            loop.RunOnceBlocking();
            continue;
        }
        if (std::exchange(state.cancel, false))
            stop.request_stop();
        auto now = std::chrono::steady_clock::now();
        if (worker.wait_for(0ms) == std::future_status::ready) {
            auto result = worker.get();
            if (!result.inventory.maps.empty()) {
                state.maps = std::move(result.inventory.maps);
                for (auto& m : state.maps)
                    m = m.substr(std::string_view("ShooterGame/Content/Maps/").size());
            }
            state.report = report(result.progress, request->world, &result);
            state.filter_events();
            screen.PostEvent(Event::Custom);
        } else if (now >= refresh) {
            unweave::Progress p;
            {
                std::lock_guard lock(mutex);
                p = snapshot;
            }
            p.tick(std::chrono::duration<double>(now - started).count());
            state.report = report(p, request->world);
            state.filter_events();
            refresh = now + 100ms;
            screen.PostEvent(Event::Custom);
        }
        loop.RunOnce();
        if (worker.valid())
            worker.wait_for(16ms);
    }
    stop.request_stop();
    if (worker.valid())
        worker.wait();
}
