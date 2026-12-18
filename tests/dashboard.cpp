#include <dashboard/dashboard.hpp>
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

void check_navigation() {
    Dashboard app;
    using ftxui::Mouse;
    auto draw = [&](int w, int h) {
        ftxui::Screen screen(w, h);
        ftxui::Render(screen, app.render({w, h}));
    };
    auto click = [&](ftxui::Box box, Mouse::Button button = Mouse::Left, int offset = 0) {
        check(box.x_max > 0, "control was rendered");
        Mouse mouse;
        mouse.x = (box.x_min + box.x_max) / 2;
        mouse.y = box.y_min + offset;
        mouse.button = button;
        app.handle(Event::Mouse("", mouse));
    };
    draw(80, 24);
    app.handle(Event::Character('?'));
    draw(80, 24);
    auto close = app.hit.shortcuts.back().first;
    check(close.y_min < app.hit.dialog.y_max, "help close action fits inside dialog");
    click(close);
    check(app.mode == Mode::browse, "click dismisses help");
    draw(140, 44);
    click(app.hit.pages[1]);
    check(app.page == 1 && app.pane == Pane::views, "click asset tab");
    draw(100, 32);
    click(app.hit.components[2]);
    check(app.component == 2 && app.events.size() == 1, "component narrows events");
    app.handle(Event::ArrowDown);
    check(app.component == 3, "keyboard continues mouse selection");
    app.handle(Event::ArrowRight);
    check(app.pane == Pane::logs, "focus diagnostics");
    app.handle(Event::ArrowLeft);
    check(app.pane == Pane::sub, "return to components");
    app.handle(Event::ArrowUpCtrl);
    check(app.pane == Pane::views, "move up in sidebar");
    app.handle(Event::ArrowDown);
    draw(100, 32);
    click(app.hit.components[1]);
    check(app.browsing && app.pane == Pane::table, "click issues tab");
    draw(100, 32);
    click(app.hit.filters, Mouse::WheelDown);
    check(app.pane == Pane::filters && app.rule == 1 && !app.issues.selected,
          "wheel targets filters");
    app.handle(Event::ArrowRight);
    check(app.pane == Pane::table && !app.issues.any, "focus without changing match logic");
    click(app.hit.table, Mouse::WheelDown);
    check(app.issues.first(22) == 3, "wheel scrolls viewport");
    draw(100, 32);
    click(app.hit.rows, Mouse::Left, 1);
    check(app.issues.selected == 4 && app.issues.inspecting, "select scrolled record");
    draw(80, 24);
    click(app.hit.inspector);
    check(app.pane == Pane::inspector, "inspector takes focus");
    app.handle(Event::ArrowUpCtrl);
    check(app.pane == Pane::table, "return to issue rows");
    click(app.hit.rows);
    check(app.issues.selected == 3, "click compressed table after resize");
    app.handle(Event::Escape);
    draw(140, 44);
    click(app.hit.rows, Mouse::Left, 24);
    check(app.issues.selected == 24, "restored row hitboxes");
    draw(140, 44);
    click(app.hit.columns[int(Field::cause)]);
    check(app.issues.sort == Field::cause && !app.issues.descending, "sort by clicked column");
    draw(140, 44);
    click(app.hit.rules.front().first);
    check(app.mode == Mode::rule, "click to edit");
    draw(140, 44);
    click(app.hit.choices[0]);
    check(app.draft.values.size() == 1 && app.control == 2, "click toggles value");
    click(app.hit.pages[0]);
    check(app.browsing && app.mode == Mode::browse && app.issues.rules[0].values.size() == 2,
          "outside click cancels without activating background");
    draw(88, 50);
    click(app.hit.search);
    for (char c : std::string("ac"))
        app.handle(Event::Character(c));
    app.handle(Event::ArrowLeft);
    app.handle(Event::Character('b'));
    check(app.query == "abc" && app.pane == Pane::table, "arrows edit search text");
}

int main() try {
    check_navigation();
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
