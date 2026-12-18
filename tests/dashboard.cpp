#include "dashboard.hpp"
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>
#include <iostream>
#include <stdexcept>

using namespace dashboard;
using ftxui::Event;

void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

int main() try {
    Dashboard app;
    auto& x = app.issues;
    auto key = [&](char c) { app.handle(Event::Character(c)); };
    app.layout = {140, 44};
    key('2');
    for (int width : {80, 88, 100, 140, 180}) {
        ftxui::Screen screen(width, 44);
        ftxui::Render(screen, app.render({width, 44}));
        int ticks = 0;
        const char* times[] = {"0.84s", "2.32s", "4.38s"};
        for (int y = 0; y < 43; y++)
            for (int col = 0; col < width; col++) {
                if (screen.at(col, y) != "┿")
                    continue;
                std::string time;
                for (int i = -2; i <= 2; ++i)
                    time += screen.at(col + i, y + 1);
                check(ticks < 3 && time == times[ticks++], "cumulative timestamp centred on tick");
            }
        check(ticks == 3, "all extraction boundaries visible");
    }
    key('3');
    key('s');
    check(!app.by_count && app.causes.front().first == "Ambiguous variant", "cause sort");
    key('S');
    check(app.causes.front().first == "Unsupported opcode", "reverse cause sort");
    app.handle(Event::Return);
    check(app.browsing && app.pane == Pane::table && x.count() == 28, "initial filtered view");
    key('c');
    app.handle(Event::End);
    int top = x.top;
    int id = x.results[x.selected];
    key('d');
    for (auto layout :
         {Layout{140, 44}, Layout{100, 32}, Layout{88, 50}, Layout{180, 36}, Layout{80, 24}}) {
        app.layout = layout;
        int cap = layout.capacity(x.inspecting);
        check(cap >= 2 && x.first(cap) + cap == x.count(), "resizing keeps last row visible");
    }
    app.layout = {140, 44};
    app.handle(Event::Escape);
    check(!x.inspecting && x.first(app.layout.capacity(false)) == top, "restore scroll");
    key('s');
    key('S');
    key('1');
    key('i');
    check(x.results[x.selected] == id, "preserve identity across sort and page switch");

    key('f');
    key('+');
    app.handle(Event::Tab);
    app.handle(Event::Tab);
    key(' ');
    app.handle(Event::Return);
    check(x.count() == 42 && x.rules.size() == 1, "categorical rule");
    app.handle(Event::Return);
    app.handle(Event::Tab);
    app.handle(Event::Tab);
    key(' ');
    app.handle(Event::Escape);
    check(x.count() == 42 && x.rules[0].values.size() == 1, "cancel rule changes");

    key('+');
    app.handle(Event::ArrowLeft);
    app.handle(Event::Tab);
    app.handle(Event::Tab);
    key('x');
    app.handle(Event::Return);
    check(app.mode == Mode::rule && x.rules.size() == 1, "reject invalid number");
    app.handle(Event::Backspace);
    key('1');
    key('5');
    app.handle(Event::Return);
    check(x.count() == 1, "numeric intersection");
    key('m');
    check(x.count() == 43, "rule union");
    key('/');
    key('b');
    key('7');
    app.handle(Event::Return);
    check(x.count() == 1 && x.records[x.results.front()].subject == "REQ-00B7",
          "search with rules");
    key('d');
    key('/');
    key('q');
    app.handle(Event::Return);
    check(!x.count() && !x.inspecting, "empty results close inspector");
    key('e');
    check(app.mode == Mode::browse, "empty export disabled");
    key('c');
    check(x.count() == 97 && !x.any, "clear search and rules");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
