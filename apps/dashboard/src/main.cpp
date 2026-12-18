#include <dashboard/dashboard.hpp>
#include <dashboard/sample.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/screen/terminal.hpp>

int main() {
    using namespace ftxui;
    dashboard::Dashboard app({dashboard::sample::report(), dashboard::sample::issues()});
    auto screen = ScreenInteractive::Fullscreen();
    screen.ForceHandleCtrlC(false);
    auto root = Renderer([&] {
        auto [w, h] = Terminal::Size();
        return app.render({w, h});
    });
    root |= CatchEvent([&](Event event) {
        bool can_quit = app.state.mode == dashboard::Mode::browse || !app.layout.fits();
        if (event == Event::CtrlC || (can_quit && event == Event::Character("q"))) {
            screen.Exit();
            return true;
        }
        return app.handle(event);
    });
    screen.Loop(root);
}
