#include "dashboard.hpp"
#include <ftxui/component/screen_interactive.hpp>

int main() {
    using namespace ftxui;
    dashboard::Dashboard app;
    auto screen = ScreenInteractive::Fullscreen();
    screen.ForceHandleCtrlC(false);
    auto root = Renderer([&] { return app.render(); });
    root |= CatchEvent([&](Event event) {
        bool can_quit = app.mode == dashboard::Mode::browse || !app.layout.fits();
        if (event == Event::CtrlC || (can_quit && event == Event::Character("q"))) {
            screen.Exit();
            return true;
        }
        return app.handle(event);
    });
    screen.Loop(root);
}
