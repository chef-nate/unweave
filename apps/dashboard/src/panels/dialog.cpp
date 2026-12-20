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
    auto navigation =
        vbox({section("Navigation"), key("1–5", "Switch page"), key("v", "Focus Views"),
              key("m / M", "Run setup"), key("Tab", "Next pane"), key("Shift+Tab", "Previous pane"),
              key("← / →", "Switch column"), key("Ctrl+↑ / ↓", "Move between panes"), blank(),
              section("Selection"), key("↑ / ↓", "Select row"),
              key("PgUp / PgDn", "Scroll one page"), key("Home / End", "First / last row"),
              key("Enter", "Open selection"), key("Esc", "Go back"), blank(),
              key("?", "Show or hide keys"), key("q", "Quit dashboard")});
    auto actions =
        vbox({section("Extraction"), key("r", "Repeat request"), key("x", "Cancel run"), blank(),
              section("Run setup"), key("Type", "Narrow paths"), key("F2–F4", "Change settings"),
              key("[ / ]", "Review batch maps"), key("Esc", "Close picker"), blank(),
              section("Diagnostics"), key("/", "Filter events"), key("c", "Clear filter"),
              key("Enter / Esc", "Apply / cancel"), blank(), key("i / e", "Results / export CSV"),
              key("s / d", "Sort / inspect")});
    return hbox({navigation | flex, separatorLight() | color(outline), text("  "), actions | flex});
}
} // namespace
Element dialog(View d) {
    Elements lines{blank()};
    std::string title;
    int height = 15;
    if (d.state.mode == Mode::maps) {
        title = "Run setup";
        height = 21;
        auto& s = d.state;
        auto& p = s.picker;
        constexpr std::array names{"One map", "All primary maps", "Texture", "Shader member",
                                   "Full SM6 collection"};
        auto option = [&](Setting field, std::string key, std::string value, bool enabled = true) {
            auto n = int(field);
            if (!enabled)
                return ends(label(key, muted), label(value, muted));
            return ends(marker(key, p.focus == field),
                        hbox({label(" ‹ ", primary) | reflect(d.hit.back[n]),
                              selectable(value, p.focus == field), label(" › ", primary)})) |
                   reflect(d.hit.settings[n]);
        };
        unweave::Request preview{.workers = p.workers,
                                 .until = p.map() ? p.endpoint : unweave::Endpoint::automatic,
                                 .all_maps = p.map(),
                                 .audit = p.workload == Workload::member ||
                                          p.workload == Workload::audit};
        if (p.workload == Workload::texture)
            preview.texture = "texture";
        auto plan = unweave::resolve(preview);
        std::string endpoint =
            plan && plan->scope != unweave::ShaderScope::none ? "Shader" : "Extract";
        lines = {option(Setting::workload, "F2  Workload", names[int(p.workload)]),
                 option(Setting::endpoint, "F3  Until",
                        preview.until == unweave::Endpoint::automatic ? "Automatic → " + endpoint
                                                                      : endpoint,
                        p.map()),
                 option(Setting::workers, "F4  Workers",
                        p.workers ? std::to_string(p.workers)
                                  : std::format("Automatic ({})", plan ? plan->workers : 0)),
                 separatorLight() | color(outline)};
        auto field = [&](Setting setting, std::string key, const std::string& text, Box& box) {
            bool active = p.focus == setting;
            lines.push_back(
                hbox({marker(key + "  ", active), active ? d.input->Render() | color(fg) | flex
                                                         : label(clipped(text, 44), muted)}) |
                reflect(box));
        };
        if (p.workload == Workload::map) {
            field(Setting::search, "Find", s.query, d.hit.picker_text);
            int count = std::min(8, int(s.matches.size()));
            int first = d.hit.first_choice =
                std::clamp(s.choice - 4, 0, int(s.matches.size()) - count);
            d.hit.choices.resize(count);
            constexpr std::array kinds{"Primary", "Sublevel", "Auxiliary"};
            for (int i = 0; i < count; ++i) {
                auto& path = s.maps[s.matches[first + i]];
                bool selected = first + i == s.choice;
                lines.push_back(
                    hbox({cell(marker(kinds[int(unweave::classify_world(path))], selected), 13),
                          selectable(clipped(path, 56), selected)}) |
                    reflect(d.hit.choices[i]));
            }
            if (count) {
                auto& path = s.maps[s.matches[s.choice]];
                for (size_t pos = 0; pos < path.size(); pos += 69)
                    lines.push_back(label(path.substr(pos, 69), info));
            }
            lines.push_back(
                label(std::format("{} matches    ↑ ↓ Select    PgUp PgDn Scroll", s.matches.size()),
                      muted));
        } else if (p.workload == Workload::member)
            field(Setting::search, "SM6 hash", p.hash, d.hit.picker_text);
        else if (p.workload == Workload::texture) {
            field(Setting::search, "Export", p.texture, d.hit.picker_text);
            field(Setting::mip, "Mip (blank for metadata)", p.mip, d.hit.mip);
        } else
            lines.push_back(label(p.map() ? "Run every primary map including streamed levels"
                                          : "Analyse all SM6 entries without a map",
                                  info));
        lines.push_back(filler());
        if (!p.error.empty())
            lines.push_back(label(p.error, failure));
        lines.push_back(
            ends(label("Tab Focus    ← → Change", muted),
                 hbox({d.hit.link(label("Enter Start    ", primary, true), Event::Return),
                       d.hit.link(label("Esc Close", muted), Event::Escape)})));
    } else if (d.state.mode == Mode::help) {
        title = "Keyboard shortcuts";
        height = 22;
        lines = {shortcuts(), separatorLight() | color(outline),
                 ends(label("m Maps   r Run   x Cancel", muted),
                      d.hit.link(label("Esc Close", primary, true), Event::Escape))};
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
    int width = d.state.mode == Mode::rule ? 66 : 76;
    auto box = hbox({text(" "),
                     panel(title, std::move(lines), height, primary, true) |
                         size(WIDTH, EQUAL, width) | reflect(d.hit.dialog),
                     text(" ")});
    if (d.layout.height >= height + 4)
        box = vbox({blank(), box, blank()});
    return box | clear_under | bgcolor(background) | center;
}
} // namespace dashboard
