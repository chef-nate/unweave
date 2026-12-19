#include <dashboard/dashboard.hpp>
#include <dashboard/live.hpp>
#include <ftxui/component/loop.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/screen/terminal.hpp>
#include <future>
#include <iostream>
#include <mutex>

int main(int argc, char** argv) {
    using namespace ftxui;
    using namespace std::chrono_literals;
    auto request = unweave::arguments(argc, argv);
    if (!request) {
        std::cerr << request.error() << '\n';
        return 2;
    }
    request->retain = false;
    dashboard::Dashboard app({{}, {}});
    auto& state = app.state;
    state.start = true;
    state.selected_map = request->world;
    auto scope = [&]() -> const std::string& {
        return request->texture.empty() ? request->world : request->texture;
    };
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
    struct Display {
        dashboard::Report report;
        dashboard::Explorer results, shaders;
        std::vector<std::string> maps;
    };
    std::future<Display> worker;
    Loop loop(&screen, root);
    auto refresh = std::chrono::steady_clock::now();
    auto started = refresh;
    while (!loop.HasQuitted()) {
        if (std::exchange(state.start, false) && !worker.valid()) {
            request->world = unweave::world_path(state.selected_map.ends_with(".umap")
                                                     ? "/Game/Maps/" + state.selected_map
                                                     : state.selected_map);
            stop = std::stop_source{};
            state.cancel = false;
            state.component = state.rule = 0;
            state.set_results({}, {});
            state.show(dashboard::Page::overview);
            snapshot = {};
            refresh = std::chrono::steady_clock::now();
            started = refresh;
            worker = std::async(std::launch::async, [&] {
                auto result = unweave::run(*request, stop.get_token(), [&](const auto& p) {
                    std::lock_guard lock(mutex);
                    if (p.status == unweave::Status::running)
                        snapshot = p;
                });
                return Display{dashboard::report(result.progress, scope(), &result),
                               dashboard::results(result), dashboard::shader_results(result),
                               std::move(result.inventory.maps)};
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
            if (!result.maps.empty()) {
                state.maps = std::move(result.maps);
                for (auto& m : state.maps)
                    m = m.substr(std::string_view("ShooterGame/Content/Maps/").size());
            }
            state.report = std::move(result.report);
            state.set_results(std::move(result.results), std::move(result.shaders));
            state.filter_events();
            screen.PostEvent(Event::Custom);
        } else if (now >= refresh) {
            unweave::Progress p;
            {
                std::lock_guard lock(mutex);
                p = snapshot;
            }
            p.tick(std::chrono::duration<double>(now - started).count());
            state.report = dashboard::report(p, scope());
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
