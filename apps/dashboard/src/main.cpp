#include <chrono>
#include <dashboard/dashboard.hpp>
#include <dashboard/live.hpp>
#include <ftxui/component/loop.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/screen/terminal.hpp>
#include <future>
#include <iostream>
#include <mutex>
#include <utility>

namespace {
struct Display {
    dashboard::Report report;
    dashboard::Explorer assets, shaders;
};
struct Output {
    std::vector<Display> pages;
    std::vector<std::string> maps;
};
Display display(const unweave::Run& result, const std::string& scope) {
    return {dashboard::report(result.progress, scope, &result), dashboard::results(result),
            dashboard::shader_results(result)};
}
} // namespace

int main(int argc, char** argv) {
    using namespace ftxui;
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "unweave-dashboard " << unweave::usage
                  << "After discovery, choose a workload in Run setup. Press M to reopen.\n";
        return 0;
    }
    auto request = unweave::arguments(argc, argv, true);
    if (!request) {
        std::cerr << request.error() << '\n';
        return 2;
    }
    dashboard::Dashboard app({{}, {}});
    auto& state = app.state;
    state.request = std::move(*request);
    state.discover = state.request.discovery();
    state.start = !state.discover;
    auto screen = ScreenInteractive::Fullscreen();
    screen.ForceHandleCtrlC(false);
    auto root = Renderer([&] {
        auto [w, h] = Terminal::Size();
        return app.render({w, h});
    });
    root |= CatchEvent([&](Event e) {
        if (e == Event::CtrlC ||
            (state.mode == dashboard::Mode::browse && e == Event::Character("q"))) {
            screen.Exit();
            return true;
        }
        return app.handle(e);
    });
    std::mutex mutex;
    unweave::Progress snapshot;
    std::stop_source stop;
    std::future<Output> worker;
    Output output;
    bool discovering = false;
    std::string scope;
    Loop loop(&screen, root);
    auto refresh = Clock::now(), published = refresh;
    auto swap_page = [&] {
        auto& page = output.pages[state.item];
        std::swap(state.report, page.report);
        std::swap(state.issues, page.assets);
        std::swap(state.other, page.shaders);
    };
    while (!loop.HasQuitted()) {
        if (!worker.valid() && (state.start || state.discover)) {
            discovering = state.discover;
            state.start = state.discover = state.cancel = false;
            state.page_count = state.item = state.switch_item = 0;
            output = {};
            auto job =
                discovering ? unweave::Request{.inputs = state.request.inputs} : state.request;
            scope = job.texture.empty() ? job.world : job.texture;
            stop = std::stop_source{};
            state.component = state.stage = 0;
            state.mode = dashboard::Mode::browse;
            state.set_results({}, {});
            snapshot = {};
            state.report = dashboard::report(snapshot, scope);
            state.show(dashboard::Page::overview);
            published = refresh = Clock::now();
            worker = std::async(std::launch::async, [&, job = std::move(job)] {
                Output out;
                out.pages.emplace_back();
                auto result = unweave::run(
                    job, stop.get_token(),
                    [&](const auto& p) {
                        if (p.status == unweave::Status::running) {
                            std::lock_guard lock(mutex);
                            snapshot = p;
                            published = Clock::now();
                        }
                    },
                    [&](const auto& item) {
                        out.pages.push_back(display(item, item.progress.world));
                    });
                if (!result.error && result.progress.status != unweave::Status::cancelled &&
                    (job.discovery() || job.all_maps)) {
                    out.maps = unweave::worlds(result.inventory);
                    if (out.maps.empty()) {
                        result.error = unweave::asset::Error{
                            unweave::asset::Stage::discovery,
                            "No worlds found. Check UNWEAVE_CONTAINERS and the mounted cook."};
                        result.progress.status = unweave::Status::failed;
                    }
                }
                out.pages.front() = display(result, scope);
                return out;
            });
        }
        if (!worker.valid()) {
            if (state.switch_item && state.page_count) {
                state.show(dashboard::Page::overview);
                swap_page();
                state.item = (state.item + (state.switch_item > 0 ? 1 : state.page_count - 1)) %
                             state.page_count;
                state.switch_item = 0;
                swap_page();
                state.component = state.rule = state.stage = 0;
                state.show(dashboard::Page::overview);
                screen.PostEvent(Event::Custom);
            }
            loop.RunOnceBlocking();
            continue;
        }
        if (std::exchange(state.cancel, false))
            stop.request_stop();
        auto now = Clock::now();
        if (worker.wait_for(0ms) == std::future_status::ready) {
            output = worker.get();
            if (!output.maps.empty())
                state.maps = std::move(output.maps);
            if (output.pages.size() > 1)
                state.page_count = output.pages.size();
            auto& page = output.pages.front();
            state.report = std::move(page.report);
            state.set_results(std::move(page.assets), std::move(page.shaders));
            if (!state.report[state.page].available())
                state.show(dashboard::Page::overview);
            state.filter_events();
            if (discovering &&
                state.report[dashboard::Page::overview].result == dashboard::Result::complete)
                app.open_picker();
            screen.PostEvent(Event::Custom);
        } else if (now >= refresh) {
            unweave::Progress p;
            {
                std::lock_guard lock(mutex);
                p = snapshot;
                p.tick(p.elapsed + std::chrono::duration<double>(Clock::now() - published).count());
            }
            state.report = dashboard::report(p, p.item ? p.world : scope);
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
