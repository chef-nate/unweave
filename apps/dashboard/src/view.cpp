#include <dashboard/dashboard.hpp>
#include <dashboard/panels.hpp>
#include <dashboard/widgets/style.hpp>

namespace dashboard {
using namespace style;
Element View::panel(Pane pane, std::string title, Elements rows, int height, Color tone) const {
    return style::panel(std::move(title), std::move(rows), height, tone, state.focused(pane),
                        state.hovered == pane) |
           reflect(hit.panel(pane));
}
Element Dashboard::render(Layout size) {
    hit = {};
    if (layout.width != size.width || layout.height != size.height) {
        state.hovered.reset();
        if (state.pane == Pane::extra && !size.roomy)
            state.pane = Pane::stats;
        if (state.pane == Pane::extraction && size.small)
            state.pane = Pane::results;
    }
    layout = size;
    View view{state, layout, hit, input};
    if (!layout.fits())
        return label(clipped("Resize to 80×24 · q Quit", layout.width), warning) | center |
               bgcolor(background);
    Elements lines{
        ends(label(state.browsing ? (state.issues.extraction ? "Asset results"
                                     : state.issues.shaders  ? "Shader entries"
                                                             : "Shader issues")
                                  : labels_for(state.page).title,
                   primary, true),
             hbox({label(state.report.activity + "  /  ", info, true),
                   label(state.report.scope + (layout.narrow || state.report.configuration.empty()
                                                   ? ""
                                                   : "  /  " + state.report.configuration),
                         muted)}))};
    if (layout.roomy && !state.browsing)
        lines.push_back(blank());
    if (layout.pad)
        lines.push_back(blank());
    lines.push_back(hbox({sidebar(view), text(std::string(layout.gap, ' ')),
                          (state.browsing ? issues(view) : summary(view)) | flex}) |
                    flex);
    if (layout.roomy)
        lines.push_back(blank());
    if (state.mode != Mode::browse)
        hit.background = hit.shortcuts.size();
    lines.push_back(footer(view));
    auto frame = panel("unweave", std::move(lines));
    if (state.mode != Mode::browse && state.mode != Mode::search)
        frame = dbox({frame, dialog(view)});
    return frame | bgcolor(background);
}
} // namespace dashboard
