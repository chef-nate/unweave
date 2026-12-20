
#include <dashboard/panels.hpp>
#include <dashboard/widgets/report.hpp>
#include <dashboard/widgets/style.hpp>

namespace dashboard {
using namespace style;
Element footer(View d) {
    Elements keys;
    auto key = [&](std::string k, std::string action, Event e) {
        keys.push_back(d.hit.link(hbox({label(k, primary, true), label(" " + action, muted)}), e));
        keys.push_back(text("  "));
    };
    if (d.state.mode == Mode::search || d.state.mode == Mode::maps || d.state.mode == Mode::rule) {
        if (d.state.mode == Mode::rule) {
            key("Tab", "Next", Event::Tab);
            if (d.state.editor.control < Control::value)
                keys.push_back(label("←→ Change  ", muted));
            else if (d.state.editor.draft.categorical())
                key("Space", "Toggle", Event::Character(" "));
        }
        if (d.state.mode == Mode::search || d.state.mode == Mode::maps ||
            d.state.editor.draft.valid())
            key("Enter", d.state.mode == Mode::maps ? "Start" : "Apply", Event::Return);
        key("Esc", "Cancel", Event::Escape);
    } else if (d.state.mode != Mode::browse)
        key("Esc", "Close", Event::Escape);
    else {
        if (d.state.running())
            key("x", "Cancel", Event::Character("x"));
        else {
            if (!d.state.browsing)
                key("m", "Setup", Event::Character("m"));
            if (d.state.page_count) {
                key("[", "Prev", Event::Character("["));
                key("]", "Next", Event::Character("]"));
            }
            key("r", "Run", Event::Character("r"));
            if (!d.state.browsing && (d.state.issues.extraction || d.state.issues.shaders) &&
                !d.state.issues.records.empty())
                key("i", "Results", Event::Character("i"));
        }
        if (!d.layout.narrow)
            key("Tab", "Pane", Event::Tab);
        keys.push_back(d.hit.link(label("←", primary), Event::ArrowLeft));
        key("→", "Focus", Event::ArrowRight);
        if (!pointer_only(d.state.pane)) {
            keys.push_back(d.hit.link(label("↑", primary), Event::ArrowUp));
            key("↓", "Select", Event::ArrowDown);
        }
        if (pointer_only(d.state.pane))
            key("/", "Filter", Event::Character("/"));
        else if (d.state.pane == Pane::filters) {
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
        } else if (d.state.pane == Pane::table && d.state.page == Page::shaders) {
            if (!d.state.causes.empty())
                key("Enter", "Edit cause", Event::Return);
        } else if (d.state.pane == Pane::views && d.state.page == Page::shaders &&
                   d.state.has_table())
            key("Enter", d.state.browsing ? "Summary" : "Browse", Event::Return);
        else if (d.state.pane == Pane::views && d.state.page == Page::assets &&
                 d.state.has_submenu())
            key("Enter", "Parts", Event::Return);
        else if (d.state.pane == Pane::views && d.state.page == Page::overview &&
                 d.state.has_table())
            key("Enter", "Pipeline", Event::Return);
        else
            key("Enter", "Open", Event::Return);
    }
    auto right = d.state.mode == Mode::browse
                     ? d.hit.link(hbox({label("?", primary, true), label(" Keys", muted)}),
                                  Event::Character("?"))
                     : blank();
    auto result = d.state.report[Page::overview].result;
    auto status = d.layout.narrow
                      ? hbox({result_label(result), label("  ", result_color(result))})
                      : label("Run: " + result_text(result) + "   ", result_color(result));
    return ends(hbox(std::move(keys)), hbox({status, right}));
}
} // namespace dashboard
