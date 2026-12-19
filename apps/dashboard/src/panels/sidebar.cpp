#include <dashboard/panels.hpp>
#include <dashboard/widgets/report.hpp>
#include <dashboard/widgets/style.hpp>
#include <span>

namespace dashboard {
using namespace style;
namespace {
struct Tab {
    std::string title;
    Element suffix{};
};
Elements navigation(std::span<const Tab> items, int selected, std::span<Box> targets, bool padded,
                    bool spaced = false) {
    Elements rows;
    rows.reserve(items.size() * (1 + spaced) + padded);
    if (padded)
        rows.push_back(blank());
    for (int i = 0; i < int(items.size()); ++i) {
        if (i && spaced)
            rows.push_back(blank());
        auto entry = marker(items[i].title, i == selected);
        if (items[i].suffix)
            entry = ends(entry, items[i].suffix);
        rows.push_back(entry | reflect(targets[i]));
    }
    return rows;
}
} // namespace
Element sidebar(View d) {
    auto l = d.layout;
    bool full = l.roomy;
    const auto& report = d.state.report;
    const auto& stage = report[d.state.page];
    std::vector<Tab> tabs;
    tabs.reserve(pages.size());
    for (auto page : pages)
        tabs.push_back({labels_for(page).tab, page == Page::overview || l.narrow
                                                  ? blank()
                                                  : result_label(report[page].result, true)});
    auto nav = navigation(tabs, int(d.state.page), d.hit.pages, full, full);
    int h = full ? 13 : l.small ? 7 : 8;
    Elements side{d.panel(Pane::views, "Views", std::move(nav), h, primary), blank()};
    Elements stats;
    if (full)
        stats.push_back(blank());
    stats.push_back(metric("Elapsed", seconds(stage.elapsed), info));
    auto result = ends(label("Result", muted), result_label(stage.result));
    if (!stage.available()) {
        side.push_back(d.panel(Pane::stats, "Stage", {result_label(stage.result)}, 0, disabled));
    } else if (d.state.page == Page::overview) {
        stats.insert(stats.end(),
                     {metric("Workers", grouped(report.workers)),
                      metric("Warnings", grouped(report.warnings), warning),
                      metric("Errors", grouped(report.errors), error_color(report.errors)),
                      result});
        if (!full && report[Page::materials].available())
            stats.push_back(metric("Materials", grouped(report.bindings.missing()), warning));
        side.push_back(d.panel(Pane::stats, l.narrow ? "Run" : "Run summary", std::move(stats),
                               full ? 10 : 0, info));
        if (full && report[Page::materials].available()) {
            side.push_back(blank());
            side.push_back(d.panel(
                Pane::extra, "Unresolved",
                {blank(), metric("Materials", grouped(report.bindings.missing()), warning), blank(),
                 d.hit.link(label("Open Materials", primary), Event::Character("4"))},
                0, secondary));
        }
    } else if (d.state.page == Page::assets && d.state.browsing) {
        side.push_back(filters(d, l.body - h - 1));
    } else if (d.state.page == Page::assets) {
        std::vector<Tab> parts_menu{{l.narrow ? "All" : "All components"}};
        for (const auto& phase : stage.phases)
            parts_menu.push_back(
                {l.narrow && !phase.short_name.empty() ? phase.short_name : phase.name});
        d.hit.components.resize(parts_menu.size());
        auto visible = std::span(parts_menu);
        auto hits = std::span(d.hit.components);
        if (l.small && visible.size() > 4) {
            int first = std::clamp(d.state.component - 2, 0, int(visible.size()) - 4);
            visible = visible.subspan(first, 4);
            hits = hits.subspan(first, 4);
            auto parts = navigation(visible, d.state.component - first, hits, false);
            side.push_back(d.panel(Pane::sub, "Components", std::move(parts), 6, secondary));
        } else {
            auto parts = navigation(visible, d.state.component, hits, full);
            const int height = std::max(int(parts.size()) + 2, full ? 10 : 7);
            side.push_back(d.panel(Pane::sub, "Components", std::move(parts), height, secondary));
        }
        side.push_back(blank());
        side.push_back(d.panel(Pane::stats, l.narrow ? "Scene" : "Scene summary",
                               {metric("Levels", grouped(report.levels)),
                                metric("Actors", grouped(report.actors)),
                                metric("Instances", grouped(report.instances))},
                               0, info));
    } else if (d.state.page == Page::shaders) {
        auto label_name = d.state.issues.shaders ? "Entries" : "Issues";
        const std::array items{
            Tab{"Summary"},
            Tab{label_name, label(std::to_string(d.state.issues.records.size()), warning)}};
        d.hit.components.resize(items.size());
        auto sub = navigation(items, d.state.browsing, d.hit.components, full);
        int sub_height = full ? 6 : 4;
        side.push_back(d.panel(Pane::sub, "Shader view", std::move(sub), sub_height, info));
        side.push_back(blank());
        if (d.state.browsing)
            side.push_back(filters(d, l.body - h - sub_height - 2));
        else {
            stats.push_back(result);
            stats.push_back(
                metric(label_name, std::to_string(d.state.issues.records.size()), warning));
            if (full) {
                stats.push_back(blank());
                stats.push_back(d.hit.link(
                    label(d.state.issues.shaders ? "i Browse entries" : "i Browse issues", primary),
                    Event::Character("i")));
            }
            side.push_back(d.panel(Pane::stats, l.narrow ? "Stage" : "Stage summary",
                                   std::move(stats), 0, info));
        }
    } else {
        bool mat = d.state.page == Page::materials;
        if (mat)
            stats.insert(stats.end(),
                         {metric("Resolved", grouped(report.bindings.done), success),
                          metric(l.narrow ? "Missing" : "Unresolved",
                                 grouped(report.bindings.missing()), warning),
                          metric("Warnings", grouped(report.material_warnings), warning)});
        else
            stats.insert(stats.end(),
                         {metric("Packaged", grouped(report.surfaces.done), success),
                          metric("Omitted", grouped(report.surfaces.missing()), warning)});
        stats.push_back(result);
        side.push_back(d.panel(Pane::stats,
                               mat ? (l.narrow ? "Materials" : "Material summary")
                                   : (l.narrow ? "Package" : "Package summary"),
                               std::move(stats), full ? 10 : 0, info));
        if (full) {
            side.push_back(blank());
            side.push_back(d.panel(
                Pane::extra, "Inspect",
                {blank(), d.hit.link(label("/ Filter events", primary), Event::Character("/")),
                 blank(), label("Details unavailable", disabled)},
                0, secondary));
        }
    }
    return vbox(std::move(side)) | size(WIDTH, EQUAL, l.side);
}
} // namespace dashboard
