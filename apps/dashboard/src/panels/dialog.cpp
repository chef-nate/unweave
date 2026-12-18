#include <algorithm>
#include <dashboard/panels.hpp>
#include <dashboard/widgets/style.hpp>
#include <dashboard/widgets/table.hpp>

namespace dashboard {
using namespace style;
namespace {
Element shortcuts() {
    auto section = [](std::string name) { return label(std::move(name), info, true); };
    auto key = [](std::string keys, std::string action) {
        return hbox({cell(label(std::move(keys), primary, true), 14), label(std::move(action))});
    };
    auto navigation = vbox(
        {section("Navigation"), key("1–5", "Switch page"), key("v", "Focus Views"),
         key("i", "Open shader issues"), key("Tab", "Next pane"), key("Shift+Tab", "Previous pane"),
         key("← / →", "Switch column"), key("Ctrl+↑ / ↓", "Move between panes"), blank(),
         section("Selection"), key("↑ / ↓", "Select row"), key("PgUp / PgDn", "Scroll one page"),
         key("Home / End", "First / last row"), key("Enter", "Open selection"),
         key("Esc", "Go back"), blank(), key("?", "Show or hide keys"),
         key("q", "Quit dashboard")});
    auto actions = vbox(
        {section("Issues and diagnostics"), key("/", "Search or filter"),
         key("s / Shift+S", "Sort / reverse"), key("d", "Toggle inspector"),
         key("e", "Preview export"), key("c", "Clear filters"), blank(), section("Issue filters"),
         key("f", "Focus filters"), key("m", "Match all / any"), key("+ / a", "Add rule"),
         key("Enter / Del", "Edit / remove rule"), blank(), section("Editing a rule"),
         key("Tab", "Next field"), key("← → / ↑ ↓", "Change / choose"),
         key("Space", "Toggle value"), key("Enter / Esc", "Apply / cancel")});
    return hbox({navigation | flex, separatorLight() | color(outline), text("  "), actions | flex});
}
} // namespace
Element dialog(View d) {
    auto& x = d.state.issues;
    Elements lines{blank()};
    std::string title;
    int height = 15;
    if (d.state.mode == Mode::maps) {
        title = "Select map";
        lines = {hbox({label("Find  ", muted), d.input->Render() | flex}), blank()};
        int first = std::max(0, d.state.choice - 4);
        int count = std::min(8, int(d.state.matches.size()) - first);
        d.hit.choices.resize(count);
        for (int i = 0; i < count; ++i) {
            auto& path = d.state.maps[d.state.matches[first + i]];
            lines.push_back(selectable(clipped(path, 60), first + i == d.state.choice) |
                            reflect(d.hit.choices[i]));
        }
        lines.push_back(filler());
        lines.push_back(label(std::format("{} matches    ↑ ↓ Select    Enter Run    Esc Close",
                                          d.state.matches.size()),
                              info));
    } else if (d.state.mode == Mode::help) {
        title = "Keyboard shortcuts";
        height = 22;
        lines = {shortcuts(), separatorLight() | color(outline),
                 ends(label("m Maps   r Run   x Cancel", muted),
                      d.hit.link(label("Esc Close", primary, true), Event::Escape))};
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
        lines.push_back(ends(label("Export unavailable", warning),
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
    int width = d.state.mode == Mode::help ? 76 : 66;
    auto box = hbox({text(" "),
                     panel(title, std::move(lines), height, primary, true) |
                         size(WIDTH, EQUAL, width) | reflect(d.hit.dialog),
                     text(" ")});
    if (d.layout.height >= height + 4)
        box = vbox({blank(), box, blank()});
    return box | clear_under | bgcolor(background) | center;
}
} // namespace dashboard
