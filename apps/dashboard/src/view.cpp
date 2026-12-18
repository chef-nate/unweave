#include <algorithm>
#include <dashboard/dashboard.hpp>
#include <dashboard/widgets/style.hpp>
#include <format>

namespace dashboard {
using namespace style;
Element summary(View);
namespace {
const std::string fields[] = {"Cause", "Origin", "Subject", "Context", "Uses"};
std::string order(const Explorer& x) { return fields[int(x.sort)] + (x.descending ? " ↓" : " ↑"); }
Element filters(View d, int h) {
    auto& x = d.state.issues;
    int w = d.layout.side - 4;
    bool full = w > 15 && h >= 17;
    Elements lines;
    auto count = std::format("{} / {}", x.count(), x.records.size());

    if (w > 15)
        lines.push_back(ends(hbox({label("Match ‹ ", muted),
                                   label(x.any ? "Any" : "All", blue, true), label(" ▾ ›", muted)}),
                             label(count, amber)));
    else {
        lines.push_back(label(x.any ? "Any (OR) ▾" : "All (AND) ▾", blue, true));
        lines.push_back(label(count + " matches", amber));
    }
    lines.front() = d.hit.link(lines.front(), Event::Character("m"));
    if (full)
        lines.push_back(blank());
    // Reserve the prompt and, when space permits, the clear shortcut.
    int available = h - 3 - int(lines.size()) - (h >= 10);
    auto cost = [&](const Rule& r) {
        if (r.field == Field::uses)
            return 1;
        return r.categorical() && r.values.size() > 1 && h >= 14 ? 3 : 2;
    };
    int first = d.state.rule;
    if (!x.rules.empty()) {
        int budget = available - cost(x.rules[first]);
        while (first > 0 && budget >= cost(x.rules[first - 1]) + full) {
            budget -= cost(x.rules[--first]) + full;
        }
    }
    if (x.rules.empty())
        lines.push_back(label("No rules", muted));
    for (int i = first; i < int(x.rules.size()); i++) {
        auto& r = x.rules[i];
        int needed = cost(r) + (i > first && full);
        if (needed > available)
            break;
        available -= needed;
        if (full && i > first)
            lines.push_back(label(repeat("─", w), track));
        auto begin = lines.size();
        bool current = i == d.state.rule;
        std::string name = fields[int(r.field)];
        std::string op = r.operators()[r.op];
        if (!full && r.categorical())
            op = r.op ? "exclude" : std::format("({})", r.values.size());
        auto title = marker(name, current);
        if (r.field == Field::uses)
            op += " " + r.input;
        lines.push_back(ends(title, label(clipped(op, w - 3 - name.size()), muted)));
        if (r.categorical()) {
            int n = cost(r) - 1;
            for (int j = 0; j < n; ++j) {
                auto s = r.values[j];
                if (w == 15 && s == "Ambiguous variant")
                    s = "Ambig. variant";
                if (w == 15 && s == "LOD request missing")
                    s = "LOD missing";
                if (j == n - 1 && n < int(r.values.size()))
                    s = clipped(s, w - 5) + " +" + std::to_string(r.values.size() - n);
                lines.push_back(label(w == 15 ? clipped(s, w) : "  " + clipped(s, w - 2)));
            }
        } else if (r.field != Field::uses)
            lines.push_back(label("  " + clipped(r.input, w - 2)));
        for (auto j = begin; j < lines.size(); ++j)
            lines[j] |= reflect(d.hit.rules.emplace_back(Box{}, i).first);
    }
    if (full && int(lines.size()) < h - 4)
        lines.push_back(blank());
    lines.push_back(ends(d.hit.link(label("+ Add rule", blue, true), Event::Character("+")),
                         w > 15 && !x.rules.empty()
                             ? d.hit.link(label("Del Remove", muted), Event::Delete)
                             : blank()));
    lines.push_back(filler());
    if (h >= 10)
        lines.push_back(d.hit.link(label("c Clear all", muted), Event::Character("c")));
    return panel("Filters", lines, 0, purple, d.state.focused(Pane::filters)) |
           reflect(d.hit.filters);
}
Element sidebar(View d) {
    auto l = d.layout;
    bool full = l.roomy;
    Elements nav;
    const char* views[] = {"Overview", "Assets", "Shaders", "Materials", "Package"};
    for (int i = 0; i < 5; ++i) {
        if (full)
            nav.push_back(blank());
        nav.push_back(
            ends(marker(views[i], d.state.page == pages[i]), label(i == 0 || l.narrow ? ""
                                                                   : i < 3            ? "Done"
                                                                                      : "Partial",
                                                                   i < 3 ? green : amber)) |
            reflect(d.hit.pages[i]));
    }
    int h = full ? 13 : l.small ? 7 : 8;
    Elements side{panel("Views", nav, h, blue, d.state.focused(Pane::views)) | reflect(d.hit.views),
                  blank()};
    Elements stats;
    if (full)
        stats.push_back(blank());
    stats.push_back(
        metric("Elapsed", std::format("{:.2f}s", d.state.report[d.state.page].elapsed), teal));
    auto partial = metric("Result", "Partial", amber);
    if (d.state.page == Page::overview) {
        stats.insert(stats.end(),
                     {metric("Workers", grouped(d.state.report.workers)),
                      metric("Warnings", grouped(d.state.report.warnings), amber),
                      metric("Errors", grouped(d.state.report.errors), green), partial});
        if (!full)
            stats.push_back(metric("Materials", grouped(d.state.report.bindings.missing()), amber));
        side.push_back(panel(l.narrow ? "Run" : "Run summary", stats, full ? 10 : 0, teal));
        if (full) {
            side.push_back(blank());
            side.push_back(panel(
                "Unresolved",
                {blank(), metric("Materials", grouped(d.state.report.bindings.missing()), amber),
                 blank(), d.hit.link(label("Open Materials", blue), Event::Character("4"))},
                0, purple));
        }
    } else if (d.state.page == Page::assets) {
        auto& phases = d.state.report[d.state.page].phases;
        d.hit.components.resize(phases.size() + 1);
        Elements parts;
        if (full)
            parts.push_back(blank());
        parts.push_back(marker(l.narrow ? "All" : "All components", !d.state.component) |
                        reflect(d.hit.components[0]));
        for (int i = 0; i < int(phases.size()); i++) {
            auto& phase = phases[i];
            parts.push_back(
                marker(l.narrow && !phase.short_name.empty() ? phase.short_name : phase.name,
                       d.state.component == i + 1) |
                reflect(d.hit.components[i + 1]));
        }
        side.push_back(
            panel("Components", parts, full ? 10 : 7, purple, d.state.focused(Pane::sub)) |
            reflect(d.hit.sub));
        side.push_back(blank());
        side.push_back(panel(
            l.narrow ? "Scene" : "Scene summary",
            {metric(l.narrow ? "Levels" : "Streamed levels", grouped(d.state.report.levels)),
             metric("Actors", grouped(d.state.report.actors)),
             metric(l.narrow ? "Instances" : "Mesh instances", grouped(d.state.report.instances))},
            0, teal));
    } else if (d.state.page == Page::shaders) {
        d.hit.components.resize(2);
        Elements sub;
        if (full)
            sub.push_back(blank());
        sub.push_back(marker("Summary", !d.state.browsing) | reflect(d.hit.components[0]));
        sub.push_back(ends(marker("Issues", d.state.browsing),
                           label(std::to_string(d.state.issues.records.size()), amber)) |
                      reflect(d.hit.components[1]));
        int sub_height = full ? 6 : 4;
        side.push_back(panel("Shader view", sub, sub_height, teal, d.state.focused(Pane::sub)) |
                       reflect(d.hit.sub));
        side.push_back(blank());
        if (d.state.browsing)
            side.push_back(filters(d, l.body - h - sub_height - 2));
        else {
            stats.push_back(metric("Result", "Complete", green));
            stats.push_back(metric("Issues", std::to_string(d.state.issues.records.size()), amber));
            if (full) {
                stats.push_back(blank());
                stats.push_back(d.hit.link(label("i Browse issues", blue), Event::Character("i")));
            }
            side.push_back(panel(l.narrow ? "Stage" : "Stage summary", stats, 0, teal));
        }
    } else {
        bool mat = d.state.page == Page::materials;
        if (mat)
            stats.insert(stats.end(),
                         {metric("Resolved", grouped(d.state.report.bindings.done), green),
                          metric(l.narrow ? "Missing" : "Unresolved",
                                 grouped(d.state.report.bindings.missing()), amber),
                          metric("Warnings", grouped(d.state.report.material_warnings), amber)});
        else
            stats.insert(stats.end(),
                         {metric("Packaged", grouped(d.state.report.surfaces.done), green),
                          metric("Omitted", grouped(d.state.report.surfaces.missing()), amber)});
        stats.push_back(partial);
        side.push_back(panel(mat ? (l.narrow ? "Materials" : "Material summary")
                                 : (l.narrow ? "Package" : "Package summary"),
                             stats, full ? 10 : 0, teal));
        if (full) {
            side.push_back(blank());
            side.push_back(
                panel("Inspect",
                      {blank(), d.hit.link(label("/ Filter events", blue), Event::Character("/")),
                       blank(), label("Details unavailable", muted)},
                      0, purple));
        }
    }
    return vbox(side) | size(WIDTH, EQUAL, l.side);
}
Element inspector(View d, const Issue& r) {
    auto l = d.layout;
    Elements lines;
    if (l.roomy)
        lines.push_back(blank());
    int width = l.narrow ? 12 : 17;
    auto field = [&](std::string name, std::string s, Color c = fg) {
        lines.push_back(hbox({cell(label(name, muted), width), label(s, c)}));
    };
    field("Cause", r.cause, amber);
    field("Origin", r.origin + " / " + r.operation);
    field("Context", r.detail);
    field("Candidates", r.candidates);
    int space = l.content - width;
    if (string_width(r.reason) > space) {
        auto split = r.reason.rfind(' ', space);
        field("Reason", r.reason.substr(0, split));
        field("", r.reason.substr(split + 1));
    } else
        field("Reason", r.reason);
    field(l.narrow ? "Missing" : "Missing input", r.missing, amber);
    field(l.narrow ? "Uses" : "Affected uses", r.affected);
    lines.push_back(filler());
    lines.push_back(
        ends(blank(), d.hit.link(label("d Hide preview", muted), Event::Character("d"))));
    return panel("Inspection: " + r.subject, lines, l.inspector, purple,
                 d.state.focused(Pane::inspector)) |
           reflect(d.hit.inspector);
}
Element table(View d) {
    auto& x = d.state.issues;
    auto l = d.layout;
    int cap = l.capacity(x.inspecting), first = x.cursor.first(x.count(), cap),
        end = std::min(first + cap, x.count());
    bool editing = d.state.mode == Mode::search;
    auto search = editing ? d.input->Render() | color(fg) | flex
                          : label(x.search.empty() ? repeat("_", l.narrow ? 8 : 16)
                                                   : clipped(x.search, l.content - 36),
                                  muted);
    auto range = std::format("{}–{} / {}  ", end ? first + 1 : 0, end, x.count());
    Elements lines{ends(hbox({label("/ Search: ‹", muted), search, label("›", muted)}) | flex |
                            reflect(d.hit.search),
                        hbox({label(range, muted), x.count() ? d.hit.link(label("e Export…", blue),
                                                                          Event::Character("e"))
                                                             : label("Disabled", muted)})),
                   ends(d.hit.link(label(std::format("{} filter rule{}", x.rules.size(),
                                                     x.rules.size() == 1 ? "" : "s"),
                                         muted),
                                   Event::Character("f")),
                        d.hit.link(label("Sort: " + order(x), muted), Event::Character("s")))};
    if (l.roomy)
        lines.push_back(blank());
    int subject = l.content > 120 ? 16 : 14, origin = l.content > 120 ? 16 : 13,
        cause = l.content > 120  ? 30
                : l.content < 88 ? 22
                                 : 26;
    auto row = [&](const Issue& r, bool selected, bool head, int n) {
        auto c = head ? muted : fg;
        auto column = [&](Field field) {
            return fields[int(field)] + (x.sort == field ? (x.descending ? " ↓" : " ↑") : "");
        };
        Elements cells{cell(
            head ? label(column(Field::subject), muted) : marker(r.subject, selected), subject)};
        if (!l.narrow)
            cells.push_back(cell(label(head ? column(Field::origin) : r.origin, c), origin));
        cells.push_back(cell(label(head ? column(Field::cause) : r.cause, selected ? amber : c),
                             l.narrow ? 23 : cause));
        if (!l.narrow)
            cells.push_back(label(head ? (x.sort == Field::context ? order(x)
                                          : l.content < 88         ? "Context"
                                                                   : "Request / shader context")
                                       : r.context,
                                  c));
        cells.push_back(filler());
        cells.push_back(label(head ? column(Field::uses) : std::to_string(r.uses),
                              selected ? blue : c, selected));
        if (head) {
            cells.front() |= reflect(d.hit.columns[int(Field::subject)]);
            if (!l.narrow) {
                cells[1] |= reflect(d.hit.columns[int(Field::origin)]);
                cells[3] |= reflect(d.hit.columns[int(Field::context)]);
            }
            cells[l.narrow ? 1 : 2] |= reflect(d.hit.columns[int(Field::cause)]);
            cells.back() |= reflect(d.hit.columns[int(Field::uses)]);
        }
        if (x.count() > cap) {
            int thumb = std::max(1, cap * cap / x.count()),
                pos = first * (cap - thumb) / (x.count() - cap);
            cells.push_back(head                          ? text("  ")
                            : n >= pos && n < pos + thumb ? label(" ┃", active)
                                                          : label(" │", track));
        }
        return hbox(cells);
    };
    lines.push_back(row({}, false, true, 0));
    Elements rows;
    for (int i = first; i < end; ++i)
        rows.push_back(row(x.records[x.results[i]], i == x.cursor.selected, false, i - first));
    if (!end)
        rows = {blank(), label("No issues match the current filters.", muted) | hcenter,
                d.hit.link(label("c Clear filters", blue), Event::Character("c")) | hcenter};
    lines.push_back(vbox(rows) | reflect(d.hit.rows));
    lines.push_back(filler());
    lines.push_back(d.hit.link(label(!end           ? "c Clear filters"
                                     : x.inspecting ? "d Hide detail"
                                                    : "d Show detail",
                                     muted),
                               Event::Character(end ? "d" : "c")));
    auto grid = panel("Shader-related issues", lines, 0, blue, d.state.focused(Pane::table)) |
                reflect(d.hit.table);
    if (!x.inspecting)
        return grid;
    return vbox({grid, blank(), inspector(d, x.records[x.results[x.cursor.selected]])});
}
Element dialog(View d) {
    auto& x = d.state.issues;
    Elements lines{blank()};
    std::string title;
    int height = 15;
    if (d.state.mode == Mode::help) {
        title = "Keyboard shortcuts";
        height = 19;
        lines.push_back(label("Navigation", teal, true));
        for (auto s : {"1–5 Pages   v Views   i Issues   q Quit",
                       "← → Switch column    Ctrl+↑ ↓ Move between panes",
                       "Tab / Shift+Tab Cycle focus    ↑ ↓ Select    Enter Open",
                       "Home / End First / last    PgUp / PgDn Scroll", ""})
            lines.push_back(label(s));
        lines.push_back(label("Tables and diagnostics", teal, true));
        for (auto s : {"/ Search    s Sort column    S Reverse    d Detail",
                       "Esc Back    e Export preview    Click a header to sort", ""})
            lines.push_back(label(s));
        lines.push_back(label("Filters", teal, true));
        for (auto s : {"f Focus    m All/Any    + Add    Enter Edit    Del Remove",
                       "c Clear filters and search    Tab Next field",
                       "← → Change    ↑ ↓ Choose    Space Toggle    Enter Apply", ""})
            lines.push_back(label(s));
        lines.push_back(d.hit.link(label("Esc Close", blue), Event::Escape));
    } else if (d.state.mode == Mode::export_view) {
        title = "Export filtered view";
        height = 12;
        lines.push_back(
            metric("Matching records", std::format("{} / {}", x.count(), x.records.size()), amber));
        lines.push_back(metric("Sort order", order(x)));
        lines.push_back(blank());
        lines.push_back(
            ends(label("Format", muted),
                 hbox({label(d.state.json ? "  CSV  " : "‹ CSV ›", d.state.json ? muted : blue) |
                           reflect(d.hit.csv),
                       text("  "),
                       label(d.state.json ? "‹ JSON ›" : "  JSON  ", d.state.json ? blue : muted) |
                           reflect(d.hit.json)})));
        lines.push_back(label("Destination (disabled)", muted));
        lines.push_back(
            label(d.state.json ? "  ./shader-issues.json" : "  ./shader-issues.csv", muted));
        lines.push_back(blank());
        lines.push_back(ends(label("Export disabled for sample data", amber),
                             d.hit.link(label("Esc Cancel", muted), Event::Escape)));
    } else {
        title = d.state.editor.adding ? "Add filter rule" : "Edit filter rule";
        auto& r = d.state.editor.draft;
        auto select = [&](int n, std::string name, std::string s) {
            return ends(marker(name, n == d.state.editor.control),
                        hbox({label("‹ ", blue) | reflect(d.hit.previous[n]),
                              label(s + " ▾ ›", d.state.editor.control == n ? blue : muted)})) |
                   reflect(d.hit.selectors[n]);
        };
        lines.push_back(select(0, "Field", fields[int(r.field)]));
        lines.push_back(select(1, "Operator", r.operators()[r.op]));
        lines.push_back(blank());
        Elements values;
        values.push_back(
            marker(r.categorical() ? "Selected values" : "Value", d.state.editor.control == 2));
        if (r.categorical()) {
            d.hit.choices.resize(d.state.editor.options.size());
            for (int i = 0; i < int(d.state.editor.options.size()); i++) {
                auto& name = d.state.editor.options[i];
                values.push_back(
                    marker((std::ranges::contains(r.values, name) ? "☑ " : "☐ ") + name,
                           d.state.editor.control == 2 && d.state.editor.choice == i) |
                    reflect(d.hit.choices[i]));
            }
        } else
            values.push_back(d.state.editor.control == 2 ? d.input->Render() | color(fg)
                                                         : label(clipped(r.input, 55)));
        lines.push_back(vbox(values) | reflect(d.hit.value));
        lines.push_back(filler());
        lines.push_back(ends(
            r.valid()
                ? d.hit.link(label("Enter Apply", blue), Event::Return)
                : label(r.field == Field::uses ? "Enter a non-negative integer" : "Choose a value",
                        red),
            hbox({d.hit.link(label("Tab Next   ", muted), Event::Tab),
                  d.hit.link(label("Esc Cancel", muted), Event::Escape)})));
    }
    return vbox({blank(),
                 hbox({text(" "),
                       panel(title, lines, height, blue, true) | size(WIDTH, EQUAL, 66) |
                           reflect(d.hit.dialog),
                       text(" ")}),
                 blank()}) |
           clear_under | bgcolor(background) | center;
}
Element footer(View d) {
    Elements keys;
    auto key = [&](std::string k, std::string action, Event e) {
        keys.push_back(d.hit.link(hbox({label(k, blue, true), label(" " + action, muted)}), e));
        keys.push_back(text("  "));
    };
    if (d.state.mode == Mode::search || d.state.mode == Mode::rule) {
        if (d.state.mode == Mode::rule) {
            key("Tab", "Next", Event::Tab);
            if (d.state.editor.control < 2)
                keys.push_back(label("←→ Change  ", muted));
            else if (d.state.editor.draft.categorical())
                key("Space", "Toggle", Event::Character(" "));
        }
        if (d.state.mode == Mode::search || d.state.editor.draft.valid())
            key("Enter", "Apply", Event::Return);
        key("Esc", "Cancel", Event::Escape);
    } else if (d.state.mode != Mode::browse)
        key("Esc", "Close", Event::Escape);
    else {
        key("Tab", "Pane", Event::Tab);
        keys.push_back(d.hit.link(label("←", blue), Event::ArrowLeft));
        key("→", "Focus", Event::ArrowRight);
        keys.push_back(d.hit.link(label("↑", blue), Event::ArrowUp));
        key("↓", "Select", Event::ArrowDown);
        if (d.state.pane == Pane::filters) {
            if (!d.state.issues.rules.empty()) {
                key("Enter", "Edit", Event::Return);
                key("Del", "Remove", Event::Delete);
            } else
                key("+", "Add", Event::Character("+"));
        } else if (d.state.pane == Pane::logs)
            key("/", "Filter", Event::Character("/"));
        else if (d.state.browsing &&
                 (d.state.pane == Pane::table || d.state.pane == Pane::inspector)) {
            if (d.state.issues.count())
                key("d", d.state.issues.inspecting ? "Hide" : "Inspect", Event::Character("d"));
            key("/", "Search", Event::Character("/"));
        } else if (d.state.pane == Pane::table && d.state.page == Page::shaders)
            key("Enter", "Edit cause", Event::Return);
        else if (d.state.pane == Pane::views && d.state.page == Page::shaders)
            key("Enter", d.state.browsing ? "Summary" : "Issues", Event::Return);
        else if (d.state.pane == Pane::views && d.state.page == Page::assets)
            key("Enter", "Parts", Event::Return);
        else if (d.state.pane == Pane::views && d.state.page == Page::overview)
            key("Enter", "Pipeline", Event::Return);
        else
            key("Enter", "Open", Event::Return);
    }
    auto right = d.state.mode == Mode::browse
                     ? d.hit.link(hbox({label("?", blue, true), label(" Keys", muted)}),
                                  Event::Character("?"))
                     : blank();
    return ends(
        hbox(keys),
        hbox({label(d.layout.narrow ? "Partial  " : "Sample run: partial   ", amber), right}));
}
} // namespace
Element Dashboard::render(Layout size) {
    hit = {};
    View view{state, layout, hit, input};
    layout = size;
    if (!layout.fits())
        return label(clipped("Sample · Resize to 80×24 · q Quit", layout.width), amber) | center |
               bgcolor(background);
    const char* titles[] = {"Overview", "Asset extraction", "Shader analysis",
                            "Material resolution", "Packaging"};
    Elements lines{
        ends(label(state.browsing ? "Shader issues" : titles[int(state.page)], blue, true),
             hbox({label("SAMPLE  /  ", amber, true),
                   label(std::string(state.report.scope) + (layout.narrow ? "" : "  /  Release"),
                         muted)}))};
    if (layout.roomy && !state.browsing)
        lines.push_back(ends(blank(), label("Run disabled", muted)));
    if (layout.pad)
        lines.push_back(blank());
    lines.push_back(hbox({sidebar(view), text(std::string(layout.gap, ' ')),
                          (state.browsing ? table(view) : summary(view)) | flex}) |
                    flex);
    if (layout.roomy)
        lines.push_back(blank());
    if (state.mode != Mode::browse)
        hit.background = hit.shortcuts.size();
    lines.push_back(footer(view));
    auto frame = panel("unweave", lines);
    if (state.mode != Mode::browse && state.mode != Mode::search)
        frame = dbox({frame, dialog(view)});
    return frame | bgcolor(background);
}
} // namespace dashboard
