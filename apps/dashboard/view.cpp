#include "dashboard.hpp"
#include "sample.hpp"
#include "style.hpp"
#include <algorithm>
#include <format>

namespace dashboard {
using namespace style;
Element summary(Dashboard&);
namespace {
const std::string fields[] = {"Cause", "Origin", "Subject", "Context", "Uses"};
std::string order(const Explorer& x) { return fields[int(x.sort)] + (x.descending ? " ↓" : " ↑"); }
Element filters(Dashboard& d, int h) {
    auto& x = d.issues;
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
    if (full)
        lines.push_back(blank());
    // Reserve the prompt and, when space permits, the clear shortcut.
    int available = h - 3 - int(lines.size()) - (h >= 10);
    auto cost = [&](const Rule& r) {
        if (r.field == Field::uses)
            return 1;
        return r.categorical() && r.values.size() > 1 && h >= 14 ? 3 : 2;
    };
    int first = d.rule;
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
        bool current = i == d.rule;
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
    }
    if (full && int(lines.size()) < h - 4)
        lines.push_back(blank());
    lines.push_back(
        ends(label("+ Add rule", blue, true), label(w > 15 ? "Del Remove" : "", muted)));
    lines.push_back(filler());
    if (h >= 10)
        lines.push_back(label("c Clear all", muted));
    return panel("Filters", lines, 0, purple, d.pane == Pane::filters);
}
Element sidebar(Dashboard& d) {
    auto l = d.layout;
    bool full = l.roomy;
    Elements nav;
    const char* views[] = {"Overview", "Assets", "Shaders", "Materials", "Package"};
    for (int i = 0; i < 5; ++i) {
        if (full)
            nav.push_back(blank());
        nav.push_back(ends(marker(views[i], d.page == i), label(i == 0 || l.narrow ? ""
                                                                : i < 3            ? "Done"
                                                                                   : "Partial",
                                                                i < 3 ? green : amber)));
    }
    int h = full ? 13 : l.small ? 7 : 8;
    Elements side{panel("Views", nav, h, blue, d.pane == Pane::views), blank()};
    Elements stats;
    if (full)
        stats.push_back(blank());
    stats.push_back(metric("Elapsed", std::format("{:.2f}s", sample::elapsed[d.page]), teal));
    auto partial = metric("Result", "Partial", amber);
    if (d.page == 0) {
        stats.insert(stats.end(), {metric("Workers", grouped(sample::workers)),
                                   metric("Warnings", grouped(sample::warnings), amber),
                                   metric("Errors", grouped(sample::errors), green), partial});
        if (!full)
            stats.push_back(metric("Materials", grouped(sample::bindings.missing()), amber));
        side.push_back(panel(l.narrow ? "Run" : "Run summary", stats, full ? 10 : 0, teal));
        if (full) {
            side.push_back(blank());
            side.push_back(
                panel("Unresolved",
                      {blank(), metric("Materials", grouped(sample::bindings.missing()), amber),
                       blank(), label("Enter: inspect", muted)},
                      0, purple));
        }
    } else if (d.page == 1) {
        Elements parts;
        if (full)
            parts.push_back(blank());
        parts.push_back(marker(l.narrow ? "All" : "All components", !d.component));
        const char* short_names[] = {"Provider", "World/scene", "Mesh/texture", "Shaders"};
        for (int i = 0; i < 4; i++)
            parts.push_back(marker(l.narrow ? short_names[i] : sample::extraction[i].name,
                                   d.component == i + 1));
        side.push_back(panel("Components", parts, full ? 10 : 7, purple, d.pane == Pane::sub));
        side.push_back(blank());
        side.push_back(
            panel(l.narrow ? "Scene" : "Scene summary",
                  {metric(l.narrow ? "Levels" : "Streamed levels", grouped(sample::levels)),
                   metric("Actors", grouped(sample::actors)),
                   metric(l.narrow ? "Instances" : "Mesh instances", grouped(sample::instances))},
                  0, teal));
    } else if (d.page == 2) {
        Elements sub;
        if (full)
            sub.push_back(blank());
        sub.push_back(marker("Summary", !d.browsing));
        sub.push_back(ends(marker("Issues", d.browsing),
                           label(std::to_string(d.issues.records.size()), amber)));
        int sub_height = full ? 6 : 4;
        side.push_back(panel("Shader view", sub, sub_height, teal, d.pane == Pane::sub));
        side.push_back(blank());
        if (d.browsing)
            side.push_back(filters(d, l.body - h - sub_height - 2));
        else {
            stats.push_back(metric("Result", "Complete", green));
            stats.push_back(metric("Issues", std::to_string(d.issues.records.size()), amber));
            if (full) {
                stats.push_back(blank());
                stats.push_back(label("Enter: browse issues", muted));
            }
            side.push_back(panel(l.narrow ? "Stage" : "Stage summary", stats, 0, teal));
        }
    } else {
        bool mat = d.page == 3;
        if (mat)
            stats.insert(stats.end(),
                         {metric("Resolved", grouped(sample::bindings.done), green),
                          metric(l.narrow ? "Missing" : "Unresolved",
                                 grouped(sample::bindings.missing()), amber),
                          metric("Warnings", grouped(sample::material_warnings), amber)});
        else
            stats.insert(stats.end(),
                         {metric("Packaged", grouped(sample::surfaces.done), green),
                          metric("Omitted", grouped(sample::surfaces.missing()), amber)});
        stats.push_back(partial);
        side.push_back(panel(mat ? (l.narrow ? "Materials" : "Material summary")
                                 : (l.narrow ? "Package" : "Package summary"),
                             stats, full ? 10 : 0, teal));
        if (full) {
            side.push_back(blank());
            side.push_back(panel("Inspect",
                                 {blank(), label("/ Filter events", muted), blank(),
                                  label("Details unavailable", muted)},
                                 0, purple));
        }
    }
    return vbox(side) | size(WIDTH, EQUAL, l.side);
}
Element inspector(const Issue& r, Layout l) {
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
    lines.push_back(ends(blank(), label("d Hide preview", muted)));
    return panel("Inspection: " + r.subject, lines, l.inspector, purple);
}
Element table(Dashboard& d) {
    auto& x = d.issues;
    auto l = d.layout;
    int cap = l.capacity(x.inspecting), first = x.first(cap),
        end = std::min(first + cap, x.count());
    bool editing = d.mode == Mode::search;
    auto search = editing ? d.input->Render() | color(fg) | flex
                          : label(x.search.empty() ? repeat("_", l.narrow ? 8 : 16)
                                                   : clipped(x.search, l.content - 36),
                                  muted);
    auto range = std::format("{}–{} / {}  ", end ? first + 1 : 0, end, x.count());
    Elements lines{
        ends(hbox({label("/ Search: ‹", muted), search, label("›", muted)}) | flex,
             hbox({label(range, muted), label(x.count() ? "e Export…" : "Disabled", muted)})),
        metric(std::format("{} filter rule{}", x.rules.size(), x.rules.size() == 1 ? "" : "s"),
               "Sort: " + order(x), muted)};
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
        rows.push_back(row(x.records[x.results[i]], i == x.selected, false, i - first));
    if (!end)
        rows = {blank(), label("No issues match the current filters.", muted) | hcenter,
                label("c Clear filters or edit a rule.", muted) | hcenter};
    lines.push_back(vbox(rows) | reflect(d.rows));
    lines.push_back(filler());
    lines.push_back(label(!end           ? "c Clear filters"
                          : x.inspecting ? "d Hide detail"
                                         : "Enter: show detail",
                          muted));
    auto grid = panel("Shader-related issues", lines, 0, blue, editing || d.pane == Pane::table);
    if (!x.inspecting)
        return grid;
    return vbox({grid, blank(), inspector(x.records[x.results[x.selected]], l)});
}
Element dialog(Dashboard& d) {
    auto& x = d.issues;
    Elements lines{blank()};
    std::string title;
    int height = 15;
    if (d.mode == Mode::help) {
        title = "Keyboard shortcuts";
        for (auto s : {"1–5 Views    v Sidebar    i Shader issues    q Quit",
                       "Tab / Shift+Tab Switch pane    ↑↓ Select    / Search",
                       "PgUp PgDn Home End Scroll results    d Toggle detail",
                       "s Sort column    S Reverse    f Focus filters",
                       "m All / Any    + Add    Enter Edit    Del Remove",
                       "c Clear rules and search    e Export preview", "",
                       "Rule editor    Tab Field / Operator / Values",
                       "←→ Change    ↑↓ Choose    Space Toggle    Enter Apply", "",
                       "Run and file export disabled for sample data."})
            lines.push_back(label(s));
        lines.push_back(label("Esc Close", blue));
    } else if (d.mode == Mode::export_view) {
        title = "Export filtered view";
        height = 12;
        lines.push_back(
            metric("Matching records", std::format("{} / {}", x.count(), x.records.size()), amber));
        lines.push_back(metric("Sort order", order(x)));
        lines.push_back(blank());
        lines.push_back(metric("Format", d.json ? "CSV    ‹ JSON ›" : "‹ CSV ›    JSON", blue));
        lines.push_back(label("Destination (disabled)", muted));
        lines.push_back(label(d.json ? "  ./shader-issues.json" : "  ./shader-issues.csv", muted));
        lines.push_back(blank());
        lines.push_back(
            ends(label("Export disabled for sample data", amber), label("Esc Cancel", muted)));
    } else {
        title = d.adding ? "Add filter rule" : "Edit filter rule";
        auto& r = d.draft;
        auto select = [&](int n, std::string name, std::string s) {
            return ends(marker(name, n == d.control),
                        label("‹ " + s + " ▾ ›", d.control == n ? blue : muted));
        };
        lines.push_back(select(0, "Field", fields[int(r.field)]));
        lines.push_back(select(1, "Operator", r.operators()[r.op]));
        lines.push_back(blank());
        lines.push_back(marker(r.categorical() ? "Selected values" : "Value", d.control == 2));
        if (r.categorical()) {
            for (int i = 0; i < int(d.options.size()); i++) {
                auto& name = d.options[i];
                lines.push_back(marker((std::ranges::contains(r.values, name) ? "☑ " : "☐ ") + name,
                                       d.control == 2 && d.choice == i));
            }
        } else
            lines.push_back(d.control == 2 ? d.input->Render() | color(fg)
                                           : label(clipped(r.input, 55)));
        lines.push_back(filler());
        lines.push_back(ends(
            r.valid()
                ? label("Enter Apply", blue)
                : label(r.field == Field::uses ? "Enter a non-negative integer" : "Choose a value",
                        red),
            label("Tab Next   Esc Cancel", muted)));
    }
    return vbox({blank(),
                 hbox({text(" "), panel(title, lines, height, blue, true) | size(WIDTH, EQUAL, 66),
                       text(" ")}),
                 blank()}) |
           clear_under | bgcolor(background) | center;
}
Element footer(const Dashboard& d) {
    Elements keys;
    auto key = [&](std::string k, std::string action) {
        keys.push_back(label(k, blue, true));
        keys.push_back(label(" " + action + "  ", muted));
    };
    if (d.mode == Mode::search) {
        key("Enter", "Apply");
        key("Esc", "Cancel");
    } else if (d.mode == Mode::rule) {
        key("Tab", "Next");
        key("←→", "Change");
        if (d.draft.categorical())
            key("Space", "Toggle");
        key("Enter", "Apply");
        key("Esc", "Cancel");
    } else if (d.mode != Mode::browse)
        key("Esc", "Close");
    else if (d.browsing && d.pane == Pane::filters) {
        key("Tab", "Table");
        key("m", "All/Any");
        key("+", "Add");
        if (!d.issues.rules.empty()) {
            key("Enter", "Edit");
            key("Del", "Remove");
        }
        key("c", "Clear");
    } else {
        key("Tab", "Pane");
        key("↑↓", "Select");
        if (d.browsing) {
            if (d.issues.count()) {
                key("Enter", d.pane == Pane::sub   ? "Summary"
                             : d.issues.inspecting ? "Close"
                                                   : "Inspect");
                key("s", "Sort");
                if (d.layout.width >= 130)
                    key("d", "Detail");
            }
            key("/", "Search");
            if (d.layout.width >= 94)
                key("f", "Rules");
            if (d.layout.width >= 130 && d.issues.count())
                key("e", "Export preview");
        } else {
            if (d.page == 2)
                key("Enter", "Issues");
            else if (d.page == 1)
                key("Enter", d.pane == Pane::sub ? "Views" : "Parts");
            else if (d.page == 0)
                key("Enter", "Inspect");
            else
                key("i", "Issues");
            if (d.page == 2 && d.layout.width >= 94)
                key("s", "Sort");
            key("/", "Filter");
        }
        if (!d.browsing || d.layout.width >= 88)
            key("?", "Help");
        key("q", "Quit");
    }
    return ends(hbox(keys), label(d.layout.narrow ? "Partial" : "Sample run: partial", amber));
}
} // namespace
Element Dashboard::render() {
    auto [w, h] = Terminal::Size();
    layout = Layout{w, h};
    if (!layout.fits())
        return label(clipped("Sample · Resize to 80×24 · q Quit", w), amber) | center |
               bgcolor(background);
    const char* titles[] = {"Overview", "Asset extraction", "Shader analysis",
                            "Material resolution", "Packaging"};
    Elements lines{ends(
        label(browsing ? "Shader issues" : titles[page], blue, true),
        hbox({label("SAMPLE  /  ", amber, true),
              label(std::string(sample::scope) + (layout.narrow ? "" : "  /  Release"), muted)}))};
    if (layout.roomy && !browsing)
        lines.push_back(ends(blank(), label("Run disabled   / Filter   ? Help", muted)));
    if (layout.pad)
        lines.push_back(blank());
    lines.push_back(hbox({sidebar(*this), text(std::string(layout.gap, ' ')),
                          (browsing ? table(*this) : summary(*this)) | flex}) |
                    flex);
    if (layout.roomy)
        lines.push_back(blank());
    lines.push_back(footer(*this));
    auto frame = panel("unweave", lines);
    if (mode != Mode::browse && mode != Mode::search)
        frame = dbox({frame, dialog(*this)});
    return frame | bgcolor(background);
}
} // namespace dashboard
