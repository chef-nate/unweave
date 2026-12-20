#include <dashboard/dashboard.hpp>
#include <dashboard/live.hpp>
#include <dashboard/sample.hpp>
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace dashboard;
using ftxui::Event;

void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

void check_navigation() {
    Dashboard app({sample::report(), sample::issues()});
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
    check(app.state.mode == Mode::browse, "click dismisses help");
    draw(140, 44);
    auto hover = [&](ftxui::Box box) {
        Mouse mouse;
        mouse.motion = Mouse::Moved;
        mouse.x = box.x_min;
        mouse.y = box.y_min;
        app.handle(Event::Mouse("", mouse));
    };
    hover(app.hit.panel(Pane::results));
    check(app.state.hovered == Pane::results && app.state.pane == Pane::views,
          "hover preserves focus");
    click(app.hit.panel(Pane::results));
    app.handle(Event::Return);
    check(app.state.pane == Pane::results && app.state.page == Page::overview,
          "coverage takes focus without opening a stage");
    app.handle(Event::TabReverse);
    check(app.state.pane == Pane::table, "reverse tab from coverage returns to pipeline");
    app.handle(Event::Tab);
    check(app.state.pane == Pane::logs, "keyboard cycle skips informational panels");
    click(app.hit.panel(Pane::extra));
    check(app.state.pane == Pane::extra, "unresolved panel takes focus");
    draw(80, 24);
    check(app.state.pane == Pane::stats, "focus follows collapsed summary");
    draw(140, 44);
    click(app.hit.pages[1]);
    check(app.state.page == Page::assets && app.state.pane == Pane::views, "click asset tab");
    draw(100, 32);
    click(app.hit.panel(Pane::timing));
    check(app.state.pane == Pane::timing, "timeline takes focus");
    app.handle(Event::ArrowLeft);
    check(app.state.pane == Pane::sub, "left from timeline reaches components");
    click(app.hit.components[2]);
    check(app.state.component == 2 && app.state.events.size() == 1, "component narrows events");
    app.handle(Event::ArrowDown);
    check(app.state.component == 3, "keyboard continues mouse selection");
    app.handle(Event::ArrowRight);
    check(app.state.pane == Pane::logs, "focus diagnostics");
    app.handle(Event::ArrowLeft);
    check(app.state.pane == Pane::sub, "return to components");
    app.handle(Event::ArrowUpCtrl);
    check(app.state.pane == Pane::views, "move up in sidebar");
    app.handle(Event::ArrowDown);
    draw(100, 32);
    click(app.hit.components[1]);
    check(app.state.browsing && app.state.pane == Pane::sub, "click issues tab preserves focus");
    app.handle(Event::ArrowRight);
    check(app.state.pane == Pane::table, "right enters the selected shader view");
    draw(100, 32);
    click(app.hit.panel(Pane::filters), Mouse::WheelDown);
    check(app.state.pane == Pane::filters && app.state.rule == 1 &&
              !app.state.issues.cursor.selected,
          "wheel targets filters");
    app.handle(Event::ArrowRight);
    check(app.state.pane == Pane::table && !app.state.issues.any,
          "focus without changing match logic");
    click(app.hit.panel(Pane::table), Mouse::WheelDown);
    check(app.state.issues.cursor.first(app.state.issues.count(), 22) == 3,
          "wheel scrolls viewport");
    draw(100, 32);
    click(app.hit.rows, Mouse::Left, 1);
    check(app.state.issues.cursor.selected == 4 && app.state.issues.inspecting,
          "select scrolled record");
    draw(80, 24);
    click(app.hit.panel(Pane::inspector));
    check(app.state.pane == Pane::inspector, "inspector takes focus");
    app.handle(Event::ArrowUpCtrl);
    check(app.state.pane == Pane::table, "return to issue rows");
    click(app.hit.rows);
    check(app.state.issues.cursor.selected == 3, "click compressed table after resize");
    app.handle(Event::Escape);
    draw(140, 44);
    click(app.hit.rows, Mouse::Left, 24);
    check(app.state.issues.cursor.selected == 24, "restored row hitboxes");
    draw(140, 44);
    click(app.hit.columns[int(Field::cause)]);
    check(app.state.issues.sort == Field::cause && !app.state.issues.descending,
          "sort by clicked column");
    draw(140, 44);
    click(app.hit.rules.front().first);
    check(app.state.mode == Mode::rule, "click to edit");
    draw(140, 44);
    click(app.hit.choices[0]);
    check(app.state.editor.draft.values.size() == 1 && app.state.editor.control == Control::value,
          "click toggles value");
    click(app.hit.pages[0]);
    check(app.state.browsing && app.state.mode == Mode::browse &&
              app.state.issues.rules[0].values.size() == 2,
          "outside click cancels without activating background");
    draw(88, 50);
    check(app.hit.columns[int(Field::origin)].x_max <= 0 &&
              app.hit.columns[int(Field::context)].x_max <= 0,
          "compact columns lose their hit targets");
    click(app.hit.columns[int(Field::cause)]);
    check(app.state.issues.sort == Field::cause && app.state.issues.descending,
          "same field sorts after compact reflow");
    click(app.hit.search);
    for (char c : std::string("ac"))
        app.handle(Event::Character(c));
    app.handle(Event::ArrowLeft);
    app.handle(Event::Character('b'));
    check(app.state.query == "abc" && app.state.pane == Pane::table, "arrows edit search text");
}

void check_report() {
    unweave::Progress progress;
    progress.packages = 3000000000U;
    check(report(progress, "")[Page::assets].counts.at(1).second == "3,000,000,000",
          "discovery count above INT_MAX");
    Rule rule{.field = Field::uses, .op = 2, .input = "3000000000"};
    check(rule.matches(Issue{.uses = progress.packages}), "wide use count filter");
    rule.input = "-1";
    check(!rule.valid(), "negative use count");

    Report data;
    auto& assets = data.stages[int(Page::assets)];
    assets.result = Result::complete;
    assets.phases = {{"Read", 1.25, ""}, {"Write", 0.75, ""}};
    assets.elapsed = 2;
    assets.events = {{"1", "first", false, 1}, {"2", "second", false, 1}, {"3", "third", false, 2}};
    Dashboard app({std::move(data), {}});
    app.state.show(Page::assets);
    ftxui::Screen screen(100, 32);
    ftxui::Render(screen, app.render({100, 32}));
    check(screen.ToString().contains("1.25s"), "render supplied phase timing");
    app.handle(Event::Return);
    app.handle(Event::ArrowDown);
    check(app.state.events == std::vector<int>{0, 1}, "filter all events for one phase");
    app.state.show(Page::shaders);
    app.state.focus_content();
    app.handle(Event::Return);
    check(!app.state.browsing, "empty categories have no drill-down");

    Explorer issues;
    issues.records = {{.cause = "rare"}, {.cause = "common"}, {.cause = "common"}};
    State state({}, std::move(issues));
    check(state.causes.front().first == "common" && state.causes.front().second == 2,
          "initial count sort is independent of input order");
}

void check_availability() {
    for (auto page : pages)
        check(!Report{}[page].available(), "stages require a live result");

    Dashboard app({report({}, ""), sample::issues()});
    auto render = [&](int width, int height) {
        ftxui::Screen screen(width, height);
        ftxui::Render(screen, app.render({width, height}));
        return screen.ToString();
    };
    const auto& discovery = app.state.report[Page::assets];
    check(discovery.available() && !discovery.counts.empty() &&
              discovery.counts.front().second == "0",
          "zero is a valid discovery count");
    for (auto size : {Layout{80, 24}, Layout{140, 44}}) {
        app.state.show(Page::overview);
        auto overview = render(size.width, size.height);
        check(overview.contains("Containers") && overview.contains("N/A"),
              "discovery results coexist with unavailable stages");
        for (auto page : {Page::shaders, Page::materials, Page::package}) {
            app.state.show(page);
            auto screen = render(size.width, size.height);
            check(screen.contains("Unavailable") && !screen.contains("REQ-") &&
                      !app.state.has_submenu() && !app.state.has_table(),
                  "unavailable pages hide details and drill-downs");
        }
        app.handle(Event::Character('i'));
        check(!app.state.browsing, "shortcut cannot reveal unavailable issues");
    }
    app.state.report.stages[int(Page::assets)].counts.clear();
    app.state.show(Page::assets);
    check(render(140, 44).contains("Extraction results") && app.state.has_submenu(),
          "empty counts preserve extraction layout and navigation");
}

void check_setup() {
    Dashboard app({{}, {}});
    auto& s = app.state;
    s.maps = {"/Game/Maps/Test/Test", "/Game/Maps/Test/Part", "/Game/Maps/Other/Part",
              "/Engine/Maps/Entry"};
    app.open_picker();
    ftxui::Screen small(80, 24);
    ftxui::Render(small, app.render({80, 24}));
    auto screen = small.ToString();
    check(screen.contains("Run setup") && screen.contains("One map") &&
              screen.contains("Enter Start") &&
              screen.contains(unweave::shader_available ? "Automatic → Shader"
                                                        : "Automatic → Extract") &&
              screen.contains("Sublevel") && screen.contains("Auxiliary") &&
              app.hit.dialog.x_min == 80 - app.hit.dialog.x_max - 1,
          "Centred setup and automatic endpoint");
    for (char c : std::string("qmrx1/"))
        app.handle(Event::Character(c));
    app.handle(Event::Return);
    check(!s.start && !s.cancel && s.matches.empty() && !s.picker.error.empty() &&
              s.query == "qmrx1/",
          "Setup owns shortcuts");
    app.handle(Event::Escape);
    app.handle(Event::Character('M'));
    app.handle(Event::F3);
    app.handle(Event::F4);
    for (char c : std::string("part"))
        app.handle(Event::Character(c));
    app.handle(Event::End);
    app.handle(Event::Return);
    check(s.request.world == "/Game/Maps/Other/Part.Part" &&
              s.request.until == unweave::Endpoint::extract && s.request.workers == 1 && s.start,
          "Exact selection and settings");
    s.start = false;
    app.open_picker();
    app.handle(Event::F2);
    check(s.selection()->all_maps && s.selection()->until == unweave::Endpoint::extract,
          "All-map endpoint");
    app.handle(Event::F2);
    app.handle(Event::Character("path"));
    app.handle(Event::Tab);
    app.handle(Event::Character("-"));
    app.handle(Event::Return);
    check(!s.start && !s.picker.error.empty(), "Negative mip");
    app.handle(Event::Backspace);
    app.handle(Event::Character("0"));
    check(s.selection()->mip == 0 && s.selection()->texture == "path" &&
              s.selection()->world.empty(),
          "Texture workload isolation");
    if (unweave::shader_available) {
        app.handle(Event::F2);
        check(!s.selection(), "Empty member");
        app.handle(Event::Character(std::string(40, 'b')));
        check(s.selection()->member.size() == 40 && !s.selection()->mip, "Member isolation");
        app.handle(Event::F2);
        check(s.selection()->audit, "Full SM6 selection");
    }
    app.handle(Event::Escape);
    check(!s.start && !s.request.world.empty(), "Dismissal preserves last run");

    unweave::Run batch;
    batch.progress.status = unweave::Status::partial;
    batch.progress.total = 2;
    batch.items.push_back({{.status = unweave::Status::failed, .world = "bad"},
                           unweave::asset::Error{unweave::asset::Stage::reading, "bad world"}});
    batch.items.push_back({{.status = unweave::Status::complete, .world = "good", .levels = 5}});
    auto summary = report(batch.progress, "", &batch);
    check(summary.errors == 1 && summary.levels == 5 &&
              summary[Page::overview].events.size() == 2 &&
              summary[Page::overview].events[0].message.contains("bad world"),
          "Lost map failure");
}

void check_export() {
    Explorer x;
    x.shaders = true;
    x.records = {{"B", "cs_6_6", "Partial", "atomic", 2},
                 {"C", "ps_6_6", "Complete", "atomic", 1},
                 {"D", "cs_6_6", "Complete", "atomic", 0},
                 {"A", "cs_6_6", "Complete", "atomic", 1},
                 {"E", "cs_6_6", "Partial", "other", 1}};
    x.search = "atomic";
    x.rules = {{Field::origin, 0, {"cs_6_6"}}, {Field::uses, 0, {}, "1"}};
    x.sort = Field::subject;
    x.descending = false;
    x.refresh();
    std::ostringstream csv;
    x.write_csv(csv);
    check(x.results == std::vector<int>{3, 0} &&
              csv.str().substr(csv.str().find('\n') + 1) ==
                  R"("A","cs_6_6","Complete","atomic",1,"","","","","","")"
                  "\r\n"
                  R"("B","cs_6_6","Partial","atomic",2,"","","","","","")"
                  "\r\n",
          "Combined filters or CSV order");

    Dashboard app({sample::report(), sample::issues()});
    app.layout = {155, 48};
    app.handle(Event::Character('3'));
    app.handle(Event::Character('i'));
    auto& table = app.state.issues;
    table = {};
    table.shaders = true;
    table.records = {{"0123456789ABCDEF", "cs_6_6", "Partial", std::string(300, 'x'), 1}};
    table.refresh();
    ftxui::Screen screen(155, 48);
    ftxui::Render(screen, app.render({155, 48}));
    check(screen.ToString().contains("0123456789…") && screen.ToString().contains("cs_6_6"),
          "Long shader context obscured identity columns");
}

int main() try {
    check_setup();
    check_export();
    check_availability();
    unweave::Run fixture{};
    auto& mesh = fixture.geometry["mesh"].value();
    auto& lod = mesh.lods.emplace_back();
    lod.positions.resize(1);
    lod.basis.resize(1);
    lod.indices.values = {0, 0, 0};
    lod.sections.emplace_back();
    lod.issues.emplace_back("Inconsistent section");
    check(lod.available() && results(fixture).records.at(0).cause == "Partial",
          "available buffers do not hide LOD diagnostics");
    fixture.geometry.clear();
    fixture.progress.status = unweave::Status::partial;
    fixture.diagnostics = {{unweave::Phase::meshes, "mesh, \"one\"", false, "Empty hull"},
                           {unweave::Phase::textures, "other", true}};
    Dashboard browse({report(fixture.progress, "/Game/Test.Test", &fixture), results(fixture)});
    browse.layout = {100, 30};
    browse.state.maps = {"Test.umap"};
    browse.handle(Event::Character('i'));
    check(browse.state.browsing && browse.state.page == Page::assets, "live asset results");
    browse.handle(Event::Character('m'));
    check(browse.state.issues.any && browse.state.mode == Mode::browse,
          "map picker does not intercept match mode");
    browse.state.issues.search = "empty hull";
    browse.state.issues.refresh();
    std::ostringstream csv;
    browse.state.issues.write_csv(csv);
    check(browse.state.issues.count() == 1 && csv.str().contains("mesh, \"\"one\"\"") &&
              !csv.str().contains("other"),
          "filtered CSV escaping");
    browse.handle(Event::Character('d'));
    check(browse.state.issues.inspecting, "inspect filtered results");
    browse.handle(Event::Escape);
    browse.handle(Event::Escape);
    check(!browse.state.browsing && browse.state.page == Page::assets, "return to assets");
    check_report();
    check_navigation();
    Dashboard live({{}, {}});
    live.layout = {100, 30};
    unweave::Progress progress{.phase = unweave::Phase::meshes};
    progress.meshes.requested = 100;
    progress.meshes.complete = 32;
    progress.instances = 6136;
    live.state.report = report(progress, "/Game/Maps/Ascent/Ascent.Ascent");
    live.state.show(Page::assets);
    ftxui::Screen compact(80, 24);
    ftxui::Render(compact, live.render({80, 24}));
    check(compact.ToString().contains("6,136"), "instance count fits the smallest sidebar");
    live.handle(Event::Character("x"));
    check(live.state.cancel && live.state.running() &&
              live.state.report[Page::shaders].result == Result::unavailable,
          "cancel live run and disable shader stage");
    progress.status = unweave::Status::cancelled;
    live.state.report = report(progress, "/Game/Maps/Ascent/Ascent.Ascent");
    check(!live.state.running() && live.state.report[Page::assets].result == Result::cancelled,
          "cancelled report");
    live.state.maps = {"/Game/Maps/Ascent/Ascent", "/Game/Maps/Summit/Summit"};
    live.handle(Event::Character("m"));
    live.handle(Event::Character("s"));
    live.handle(Event::Character("u"));
    live.handle(Event::Character("m"));
    live.handle(Event::Return);
    check(live.state.start && live.state.request.world == "/Game/Maps/Summit/Summit.Summit",
          "select map by substring");
    Dashboard app({sample::report(), sample::issues()});
    auto& x = app.state.issues;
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
    check(!app.state.by_count && app.state.causes.front().first == "Ambiguous variant",
          "cause sort");
    key('S');
    check(app.state.causes.front().first == "Unsupported opcode", "reverse cause sort");
    app.handle(Event::Return);
    check(app.state.browsing && app.state.pane == Pane::table && x.count() == 28,
          "initial filtered view");
    key('e');
    check(app.state.mode == Mode::browse, "export unavailable even with matching records");
    key('c');
    app.handle(Event::End);
    int top = x.cursor.top;
    int id = x.results[x.cursor.selected];
    key('d');
    for (auto layout :
         {Layout{140, 44}, Layout{100, 32}, Layout{88, 50}, Layout{180, 36}, Layout{80, 24}}) {
        app.layout = layout;
        int cap = layout.capacity(x.inspecting);
        check(cap >= 2 && x.cursor.first(x.count(), cap) + cap == x.count(),
              "resizing keeps last row visible");
    }
    app.layout = {140, 44};
    app.handle(Event::Escape);
    check(!x.inspecting && x.cursor.first(x.count(), app.layout.capacity(false)) == top,
          "restore scroll");
    key('s');
    key('S');
    key('1');
    key('i');
    check(x.results[x.cursor.selected] == id, "preserve identity across sort and page switch");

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
    check(app.state.mode == Mode::rule && x.rules.size() == 1, "reject invalid number");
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
    key('c');
    check(x.count() == 97 && !x.any, "clear search and rules");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
