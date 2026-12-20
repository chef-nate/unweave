#include "panels.hpp"
#include "widgets/style.hpp"
#include "widgets/table.hpp"
#include <algorithm>

namespace dashboard {
using namespace style;
namespace {
Element inspector(View d, const Issue& r) {
    auto l = d.layout;
    Elements lines;
    if (l.roomy)
        lines.push_back(blank());
    int width = l.narrow ? 12 : 17;
    auto field = [&](std::string name, std::string s, Color c = fg) {
        lines.push_back(hbox({cell(label(name, muted), width), label(s, c)}));
    };
    if (d.state.issues.shaders) {
        field("Shader", r.subject);
        field("Profile", r.origin + " · " + r.cause);
        field("Container", r.candidates);
        field("Archive", r.detail);
        field("Trace", r.context);
        field("Issue", r.reason.empty() ? "None" : r.reason);
        field("Associations", r.affected);
    } else if (d.state.issues.extraction) {
        field("Subject", r.subject);
        field("Origin", r.origin + " " + r.operation);
        field("Status", r.cause);
        field("Container", r.candidates.empty() ? "N/A" : r.candidates);
        field("Summary", r.reason);
        auto width_left = std::max(1, l.content - width - 4);
        field("Detail", r.detail.substr(0, width_left));
        if (r.detail.size() > size_t(width_left))
            field("", r.detail.substr(width_left));
    } else {
        field("Cause", r.cause, warning);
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
        field(l.narrow ? "Missing" : "Missing input", r.missing, warning);
        field(l.narrow ? "Uses" : "Affected uses", r.affected);
    }
    lines.push_back(filler());
    lines.push_back(
        ends(blank(), d.hit.link(label("d Hide detail", muted), Event::Character("d"))));
    return d.panel(Pane::inspector, "Inspection: " + r.subject, std::move(lines), l.inspector,
                   secondary);
}
} // namespace
Element issues(View d) {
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
                        hbox({label(range, muted),
                              (x.extraction || x.shaders)
                                  ? d.hit.link(label("e Export", primary), Event::Character("e"))
                                  : label("Export N/A", disabled)})),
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
    // One column definition drives both visible cells and header hit targets.
    struct Column {
        Field field;
        int width;
        bool visible = true;
    };
    const std::array columns{Column{Field::subject, subject},
                             Column{Field::origin, origin, !l.narrow},
                             Column{Field::cause, l.narrow ? 23 : cause},
                             Column{Field::context, 0, !l.narrow}, Column{Field::uses, 0}};
    auto row = [&](const Issue* issue, bool selected, int n) {
        Elements cells;
        cells.reserve(columns.size() + 2);
        for (auto [field, width, visible] : columns) {
            if (!visible)
                continue;
            if (field == Field::uses)
                cells.push_back(filler());
            if (!issue) {
                auto name = field == Field::context && x.sort != field && l.content >= 88
                                ? (x.extraction ? "Asset context" : "Request / shader context")
                                : fields[int(field)];
                cells.push_back(
                    heading(name, x.sort == field, x.descending, d.hit.columns[int(field)], width));
                continue;
            }
            Element value;
            switch (field) {
            case Field::subject:
                value = marker(clipped(issue->subject, width - 3), selected);
                break;
            case Field::origin:
                value = label(clipped(issue->origin, width - 1));
                break;
            case Field::cause:
                value = label(clipped(issue->cause, width - 1), selected ? warning : fg);
                break;
            case Field::context:
                // Let long shader descriptions shrink before the identity columns.
                value = label(issue->context) | xflex_shrink;
                break;
            case Field::uses:
                value = selectable(" " + std::to_string(issue->uses), selected);
                break;
            case Field::count:
                continue;
            }
            cells.push_back(width ? cell(value, width) : value);
        }
        if (x.count() > cap) {
            int thumb = std::max(1, cap * cap / x.count()),
                pos = first * (cap - thumb) / (x.count() - cap);
            cells.push_back(!issue                        ? text("  ")
                            : n >= pos && n < pos + thumb ? label(" ┃", active)
                                                          : label(" │", track));
        }
        return hbox(std::move(cells));
    };
    lines.push_back(row(nullptr, false, 0));
    Elements rows;
    rows.reserve(end - first);
    for (int i = first; i < end; ++i)
        rows.push_back(row(&x.records[x.results[i]], i == x.cursor.selected, i - first));
    if (!end)
        rows = {blank(), label("No records match the current filters.", muted) | hcenter,
                d.hit.link(label("c Clear filters", primary), Event::Character("c")) | hcenter};
    lines.push_back(vbox(std::move(rows)) | reflect(d.hit.rows));
    lines.push_back(filler());
    if (!x.export_status.empty())
        lines.push_back(label(x.export_status, info));
    else
        lines.push_back(d.hit.link(label(!end           ? "c Clear filters"
                                         : x.inspecting ? "d Hide detail"
                                                        : "d Show detail",
                                         muted),
                                   Event::Character(end ? "d" : "c")));
    auto grid = d.panel(Pane::table,
                        x.extraction ? "Extraction results"
                        : x.shaders  ? "Shader entries"
                                     : "Shader-related issues",
                        std::move(lines), 0, primary);
    if (!x.inspecting)
        return grid;
    return vbox({grid, blank(), inspector(d, x.records[x.results[x.cursor.selected]])});
}
} // namespace dashboard
