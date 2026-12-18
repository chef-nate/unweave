#pragma once
#include <dashboard/view.hpp>
namespace dashboard {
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
