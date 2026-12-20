#pragma once
#include "widgets/theme.hpp"
#include <dashboard/view.hpp>
namespace dashboard {
struct View {
    const State& state;
    const Layout& layout;
    Targets& hit;
    const ftxui::Component& input;
    ftxui::Element panel(Pane pane, std::string title, ftxui::Elements rows, int height = 0,
                         ftxui::Color tone = style::primary) const;
};

struct PageLabels {
    const char *tab, *title, *timing, *diagnostics;
};
inline constexpr std::array<PageLabels, pages.size()> labels{{
    {"Overview", "Overview", "", "Diagnostics"},
    {"Assets", "Asset extraction", "Extraction timeline", "Asset diagnostics"},
    {"Shaders", "Shader analysis", "Shader execution time", "Shader diagnostics"},
    {"Materials", "Material resolution", "Material timeline", "Material diagnostics"},
    {"Package", "Packaging", "Packaging execution time", "Package diagnostics"},
}};
inline const PageLabels& labels_for(Page page) { return labels[int(page)]; }
ftxui::Element sidebar(View view);
ftxui::Element filters(View view, int height);
ftxui::Element issues(View view);
ftxui::Element summary(View view);
ftxui::Element diagnostics(View view, int height);
ftxui::Element dialog(View view);
ftxui::Element footer(View view);
} // namespace dashboard
