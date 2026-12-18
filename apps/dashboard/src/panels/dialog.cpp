#include <algorithm>
#include <dashboard/panels.hpp>
#include <dashboard/widgets/style.hpp>
#include <dashboard/widgets/table.hpp>

namespace dashboard {
using namespace style;
Element dialog(View d) {
    auto& x = d.state.issues;
    Elements lines{blank()};
    std::string title;
    int height = 15;
    if (d.state.mode == Mode::help) {
        title = "Keyboard shortcuts";
        height = 19;
        lines.push_back(label("Navigation", info, true));
        for (auto s : {"1–5 Pages   v Views   i Issues   q Quit",
                       "← → Switch column    Ctrl+↑ ↓ Move between panes",
                       "Tab / Shift+Tab Cycle focus    ↑ ↓ Select    Enter Open",
                       "Home / End First / last    PgUp / PgDn Scroll", ""})
            lines.push_back(label(s));
        lines.push_back(label("Tables and diagnostics", info, true));
        for (auto s : {"/ Search    s Sort column    S Reverse    d Detail",
                       "Esc Back    e Export preview    Click a header to sort", ""})
            lines.push_back(label(s));
        lines.push_back(label("Filters", info, true));
        for (auto s : {"f Focus    m All/Any    + Add    Enter Edit    Del Remove",
                       "c Clear filters and search    Tab Next field",
                       "← → Change    ↑ ↓ Choose    Space Toggle    Enter Apply", ""})
            lines.push_back(label(s));
        lines.push_back(d.hit.link(label("Esc Close", primary), Event::Escape));
    } else if (d.state.mode == Mode::export_view) {
        title = "Export filtered view";
        height = 12;
        lines.push_back(metric("Matching records",
                               std::format("{} / {}", x.count(), x.records.size()), warning));
        lines.push_back(metric("Sort order", order(x)));
        lines.push_back(blank());
        lines.push_back(ends(
            label("Format", muted),
            hbox({label(d.state.json ? "  CSV  " : "‹ CSV ›", d.state.json ? muted : selection) |
                      reflect(d.hit.csv),
                  text("  "),
                  label(d.state.json ? "‹ JSON ›" : "  JSON  ", d.state.json ? selection : muted) |
                      reflect(d.hit.json)})));
        lines.push_back(label("Destination (disabled)", disabled));
        lines.push_back(
            label(d.state.json ? "  ./shader-issues.json" : "  ./shader-issues.csv", muted));
        lines.push_back(blank());
        lines.push_back(ends(label("Export disabled for sample data", warning),
                             d.hit.link(label("Esc Cancel", muted), Event::Escape)));
    } else {
        title = d.state.editor.adding ? "Add filter rule" : "Edit filter rule";
        auto& r = d.state.editor.draft;
        auto select = [&](Control control, std::string name, std::string s) {
            int n = int(control);
            return ends(marker(name, control == d.state.editor.control),
                        hbox({label("‹ ", primary) | reflect(d.hit.previous[n]),
                              label(s + " ▾ ›",
                                    d.state.editor.control == control ? selection : muted)})) |
                   reflect(d.hit.selectors[n]);
        };
        lines.push_back(select(Control::field, "Field", fields[int(r.field)]));
        lines.push_back(select(Control::op, "Operator", r.operators()[r.op]));
        lines.push_back(blank());
        Elements values;
        values.push_back(marker(r.categorical() ? "Selected values" : "Value",
                                d.state.editor.control == Control::value));
        if (r.categorical()) {
            d.hit.choices.resize(d.state.editor.options.size());
            for (int i = 0; i < int(d.state.editor.options.size()); i++) {
                auto& name = d.state.editor.options[i];
                values.push_back(
                    marker((std::ranges::contains(r.values, name) ? "☑ " : "☐ ") + name,
                           d.state.editor.control == Control::value && d.state.editor.choice == i) |
                    reflect(d.hit.choices[i]));
            }
        } else
            values.push_back(d.state.editor.control == Control::value
                                 ? d.input->Render() | color(fg)
                                 : label(clipped(r.input, 55)));
        lines.push_back(vbox(std::move(values)) | reflect(d.hit.value));
        lines.push_back(filler());
        lines.push_back(ends(
            r.valid()
                ? d.hit.link(label("Enter Apply", primary), Event::Return)
                : label(r.field == Field::uses ? "Enter a non-negative integer" : "Choose a value",
                        failure),
            hbox({d.hit.link(label("Tab Next   ", muted), Event::Tab),
                  d.hit.link(label("Esc Cancel", muted), Event::Escape)})));
    }
    return vbox({blank(),
                 hbox({text(" "),
                       panel(title, std::move(lines), height, primary, true) |
                           size(WIDTH, EQUAL, 66) | reflect(d.hit.dialog),
                       text(" ")}),
                 blank()}) |
           clear_under | bgcolor(background) | center;
}
} // namespace dashboard
