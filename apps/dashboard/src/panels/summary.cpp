#include <algorithm>
#include <dashboard/panels.hpp>
#include <dashboard/widgets/charts.hpp>
#include <dashboard/widgets/report.hpp>
#include <dashboard/widgets/style.hpp>
#include <dashboard/widgets/table.hpp>

namespace dashboard {
using namespace style;
namespace {
Elements pipeline(View d) {
    auto l = d.layout;
    Elements stages_list;
    int name = l.narrow ? 21 : 25, result = l.narrow ? 10 : 14;
    int width = l.content - name - result - 9;
    Elements rows;
    if (l.roomy)
        rows.push_back(blank());
    rows.push_back(hbox({cell(label("Stage", muted), name), cell(label("Result", muted), result),
                         cell(label("Time", muted), 7, true),
                         label(width >= 17 ? "  Relative duration" : "  Duration", muted)}));
    auto stages = std::span(pages).subspan(1);
    double longest = 0;
    for (auto page : stages)
        if (d.state.report[page].available())
            longest = std::max(longest, d.state.report[page].elapsed);
    for (auto page : stages) {
        int i = stages_list.size();
        const auto& stage = d.state.report[page];
        auto title =
            selectable(labels_for(page).title, d.state.focused(Pane::table) && i == d.state.stage);
        stages_list.push_back(hbox(
            {cell(title, name), cell(result_label(stage.result, l.narrow), result),
             cell(label(stage.available() ? seconds(stage.elapsed) : "N/A"), 7, true), text("  "),
             bar(width, stage.available() && longest ? stage.elapsed / longest : 0,
                 series[i % series.size()])}));
    }
    rows.push_back(vbox(std::move(stages_list)) | reflect(d.hit.summary_rows));
    return rows;
}
Elements shader_results(View d) {
    auto l = d.layout;
    const auto& report = d.state.report;
    auto rows = coverage(l, {report.shaders});
    if (!l.small)
        rows.push_back(blank());
    auto width = size(WIDTH, EQUAL, l.narrow ? 38 : 55);
    rows.push_back(
        ends(heading("Diagnostic category", !d.state.by_count, !d.state.reverse, d.hit.name),
             heading("Records", d.state.by_count, !d.state.reverse, d.hit.count)) |
        width);
    Elements list;
    for (auto& [cause, count] : d.state.causes) {
        bool selected = d.state.focused(Pane::table) && int(list.size()) == d.state.cause;
        list.push_back(ends(selectable(cause, selected), label(std::to_string(count), warning)) |
                       width);
    }
    rows.push_back(vbox(std::move(list)) | reflect(d.hit.summary_rows));
    return rows;
}
Elements material_results(View d) {
    auto l = d.layout;
    const auto& report = d.state.report;
    Elements rows;
    if (l.roomy)
        rows.push_back(blank());
    auto& bindings = report.bindings;
    rows.push_back(metric(bindings.label,
                          std::format("{} / {}    {}", grouped(bindings.done),
                                      grouped(bindings.total), percentage(bindings.fraction())),
                          warning));
    rows.push_back(bar(l.content, bindings.fraction(), warning));
    rows.push_back(blank());
    auto table = unresolved_share(l, report.unresolved);
    rows.insert(rows.end(), table.begin(), table.end());
    return rows;
}
Elements package_results(View d) {
    auto l = d.layout;
    const auto& report = d.state.report;
    auto rows = coverage(l, {report.surfaces});
    rows.push_back(blank());
    rows.push_back(ends(label(grouped(report.surfaces.missing()) + " surfaces omitted", warning),
                        label(grouped(report.surfaces.total) + " total", muted)));
    rows.push_back(label("Omission details unavailable", disabled));
    return rows;
}
} // namespace
Element summary(View d) {
    auto l = d.layout;
    const auto& report = d.state.report;
    const auto& stage = report[d.state.page];
    Elements blocks;
    int remaining = l.body;
    auto block = [&](Pane pane, std::string name, Elements rows, int height,
                     Color accent = primary) {
        blocks.push_back(d.panel(pane, std::move(name), std::move(rows), height, accent));
        remaining -= height;
        if (!l.small) {
            blocks.push_back(blank());
            --remaining;
        }
    };
    auto counts = [&](int capacity = 0) {
        Elements rows;
        auto* items = &stage.counts;
        auto component = d.state.component;
        if (d.state.page == Page::assets && component > 0 &&
            size_t(component) <= stage.phases.size() && !stage.phases[component - 1].counts.empty())
            items = &stage.phases[component - 1].counts;
        auto visible = std::span(*items);
        if (capacity && visible.size() > size_t(capacity)) {
            int first = std::clamp(d.state.cause, 0, int(visible.size()) - capacity + 1);
            rows.push_back(label(std::format("↑ ↓ Scroll   {}–{} / {}", first + 1,
                                             first + capacity - 1, visible.size()),
                                 info));
            visible = visible.subspan(first, capacity - 1);
        }
        for (auto& [key, value] : visible)
            rows.push_back(metric(key, value));
        if (rows.empty())
            rows.push_back(label("N/A", disabled));
        return rows;
    };
    if (!stage.available()) {
        block(Pane::results, labels_for(d.state.page).title, {label("Unavailable", disabled)}, 5);
    } else if (d.state.page == Page::overview) {
        block(Pane::table, "Pipeline", pipeline(d), l.roomy ? 10 : 7);
        block(Pane::results, "Results", counts(), 8);
    } else {
        auto timing = timeline(l, stage, d.state.page == Page::shaders ? secondary : warning);
        int height = l.roomy ? (d.state.page == Page::assets || d.state.page == Page::materials
                                    ? std::max(10, int(timing.size()) + 2)
                                    : 9)
                             : int(timing.size()) + 2;
        block(Pane::timing, labels_for(d.state.page).timing, std::move(timing), height);
        if (d.state.page == Page::assets) {
            if (!l.small) {
                Elements lines;
                if (l.roomy)
                    lines.push_back(blank());
                lines.push_back(ends(
                    l.roomy
                        ? label("Result: " + result_text(stage.result), result_color(stage.result))
                        : result_label(stage.result),
                    hbox({label(stage.diagnostic_summary, warning), label(" / ", muted),
                          label(grouped(report.errors) + " errors", error_color(report.errors))})));
                block(Pane::extraction, "Extraction summary", std::move(lines), l.roomy ? 4 : 3,
                      info);
            }
            block(Pane::results, "Extraction results", counts(), 7);
        } else if (d.state.page == Page::shaders) {
            int h = l.roomy ? 15 : l.small ? 10 : 11;
            block(Pane::table, "Shader analysis results",
                  stage.counts.empty() ? shader_results(d) : counts(h - 2), h);
        } else if (d.state.page == Page::materials) {
            block(Pane::results, "Material resolution", material_results(d), l.roomy ? 13 : 9);
        } else {
            block(Pane::results, "Packaging results", package_results(d), l.roomy ? 11 : 8);
        }
    }
    blocks.push_back(diagnostics(d, remaining));
    return vbox(std::move(blocks));
}
} // namespace dashboard
