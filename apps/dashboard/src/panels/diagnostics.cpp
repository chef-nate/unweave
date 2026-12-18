#include <algorithm>
#include <dashboard/panels.hpp>
#include <dashboard/widgets/style.hpp>

namespace dashboard {
using namespace style;
Element diagnostics(View d, int height) {
    auto& l = d.layout;
    const auto& stage = d.state.report[d.state.page];
    bool editing = d.state.mode == Mode::search;
    auto query =
        editing ? d.input->Render() | color(fg) | flex
                : label(d.state.log_search.empty() ? "all"
                                                   : clipped(d.state.log_search, l.content - 30),
                        muted);
    int capacity = std::max(1, height - 3);
    d.hit.log_capacity = capacity;
    int first = d.state.log.first(d.state.events.size(), capacity);
    auto total = stage.available() ? stage.diagnostic_summary : "";
    if (int(d.state.events.size()) > capacity)
        total = std::format("{} / {}  ", d.state.log.selected + 1, d.state.events.size()) + total;
    Elements rows{ends(hbox({label("/ Filter: ", muted), query}) | flex | reflect(d.hit.search),
                       label(total, warning))};
    Elements visible;
    for (int i = first; i < std::min(first + capacity, int(d.state.events.size())); ++i) {
        auto& event = stage.events[d.state.events[i]];
        bool selected = d.state.focused(Pane::logs) && i == d.state.log.selected;
        visible.push_back(
            hbox({selectable(event.time, selected, muted),
                  event.error     ? label("  ERROR  ", failure)
                  : event.warning ? label("  WARN   ", warning)
                                  : label("  INFO   ", info),
                  label(clipped(event.message, l.content - 17), selected ? selection : fg)}));
    }
    if (visible.empty())
        rows.push_back(label(stage.available() ? "No matching events" : "N/A", muted));
    else
        rows.push_back(vbox(std::move(visible)) | reflect(d.hit.log_rows));
    return d.panel(Pane::logs, labels_for(d.state.page).diagnostics, std::move(rows), 0, info);
}
} // namespace dashboard
