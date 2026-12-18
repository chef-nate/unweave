#include "dashboard.hpp"
#include "sample.hpp"
#include "style.hpp"
#include <algorithm>
#include <cmath>
#include <format>

namespace dashboard {
using namespace style;
namespace {
const Color series[] = {blue, purple, teal, amber};
std::string seconds(double n) { return std::format("{:.2f}s", n); }
Element bar(int width, double ratio, Color c) {
    int n = std::lround(width * ratio);
    if (ratio < 1)
        n = std::min(n, width - 1);
    return hbox({label(repeat("━", n), c), label(repeat("━", width - n), track)});
}
Elements pipeline(Layout l) {
    int name = l.narrow ? 21 : 25, result = l.narrow ? 10 : 14;
    int width = l.content - name - result - 9;
    Elements rows;
    if (l.roomy)
        rows.push_back(blank());
    rows.push_back(hbox({cell(label("Stage", muted), name), cell(label("Result", muted), result),
                         cell(label("Time", muted), 7, true),
                         label(width >= 17 ? "  Relative duration" : "  Duration", muted)}));
    const char* stages[] = {"Asset extraction", "Shader analysis", "Material resolution",
                            "Packaging"};
    for (int i = 0; i < 4; i++) {
        double t = sample::elapsed[i + 1];
        rows.push_back(
            hbox({cell(label(stages[i]), name),
                  cell(label(i < 2 ? "Complete" : "Partial", i < 2 ? green : amber), result),
                  cell(label(seconds(t)), 7, true), text("  "),
                  bar(width, t / sample::elapsed[1], series[i])}));
    }
    return rows;
}
Elements coverage(Layout l, std::initializer_list<sample::Coverage> data, bool share = false) {
    int name = share ? 25 : l.narrow ? 20 : 25;
    int number = share ? 6 : 16;
    int ratio = l.narrow ? 7 : 10;
    int width = l.content - name - number - ratio - 2;
    Elements rows;
    if (l.roomy)
        rows.push_back(blank());
    rows.push_back(
        hbox({cell(label(share ? "Unresolved category" : "Category", muted), name),
              cell(label(share ? "Count" : "Resolved / total", muted), number, true), filler(),
              label(share      ? "Share"
                    : l.narrow ? "Cover"
                               : "Coverage",
                    muted)}));
    for (auto [category, n, total] : data) {
        double fraction = double(n) / total;
        Color c = fraction >= .99 ? green : amber;
        rows.push_back(hbox(
            {cell(label(category), name),
             cell(label(share ? grouped(n) : grouped(n) + " / " + grouped(total)), number, true),
             text("  "), bar(width, fraction, c),
             cell(label(std::format("{:.1f}%", 100 * fraction), c), ratio, true)}));
    }
    return rows;
}
Elements timeline(Layout l, int page) {
    const auto& phases = page == 1 ? sample::extraction : sample::materials;
    bool split = page == 1 || page == 3;
    double elapsed = sample::elapsed[page];
    int w = l.content;
    Elements lines;
    if (l.roomy)
        lines.push_back(blank());
    lines.push_back(
        ends(hbox({label("Elapsed ", muted), label(std::format("{:.2f} s", elapsed), teal, true)}),
             label(split ? (l.roomy ? "Wall-clock phase durations" : "Wall-clock phases")
                         : "Wall-clock duration",
                   muted)));
    if (split) {
        if (l.roomy)
            lines.push_back(blank());
        Elements graph, legend;
        std::string scale(w, ' ');
        int next = 0;
        auto stamp = [&](int tick, std::string value, bool endpoint = false) {
            int length = int(value.size());
            int column = endpoint ? w - length : tick - length / 2;
            if (column < next || column + length > w)
                return;
            scale.replace(column, length, value);
            next = column + length + 1;
        };
        double sum = 0;
        int start = 0;
        for (int i = 0; i < int(phases.size()); ++i) {
            sum += phases[i].seconds;
            bool last = i + 1 == int(phases.size());
            int tick = last ? w : std::lround((w - 1) * sum / elapsed);
            graph.push_back(label(repeat("━", tick - start), series[i]));
            if (!last) {
                graph.push_back(label("┿", muted));
                stamp(tick, seconds(sum));
            }
            start = tick + 1;
        }
        // Phase labels take priority over endpoints on narrow terminals.
        stamp(w, seconds(elapsed), true);
        auto zero = seconds(0);
        if (scale.find_first_not_of(' ') > zero.size())
            scale.replace(0, zero.size(), zero);
        lines.push_back(hbox(graph));
        lines.push_back(label(scale, muted));
        if (l.roomy)
            lines.push_back(blank());
        int columns = w >= 104 || l.roomy ? 4 : 2;
        for (int i = 0; i < 4; i++) {
            auto name = label(std::string("━ ") + phases[i].name, series[i], true);
            auto time = label(seconds(phases[i].seconds), muted);
            legend.push_back(cell(l.roomy ? vbox({name, hbox({text("  "), time})})
                                          : hbox({name, text(" "), time}),
                                  w / columns));
            if (int(legend.size()) == columns) {
                lines.push_back(hbox(legend));
                legend.clear();
            }
        }
    } else {
        lines.push_back(bar(w, 1, page == 2 ? purple : amber));
        lines.push_back(metric("0s", seconds(elapsed), muted));
        if (l.roomy) {
            lines.push_back(blank());
            lines.push_back(
                label("Component timings appear here when reported by the pipeline.", muted));
        }
    }
    return lines;
}
Element diagnostics(Dashboard& d, int height) {
    auto& l = d.layout;
    int p = d.page;
    bool editing = d.mode == Mode::search;
    auto query =
        editing
            ? d.input->Render() | color(fg) | flex
            : label(d.log_search.empty() ? "all" : clipped(d.log_search, l.content - 30), muted);
    Elements rows{
        ends(hbox({label("/ Filter: ", muted), query}) | flex, label(sample::totals[p], amber))};
    int index = 0;
    for (auto& event : sample::events[p]) {
        if (p == 1 && d.component && ++index != d.component)
            continue;
        if (!contains_text(event.message, d.log_search) &&
            !contains_text(event.warning ? "WARN" : "INFO", d.log_search))
            continue;
        if (int(rows.size()) >= height - 2)
            break;
        rows.push_back(hbox({label(event.time, muted),
                             event.warning ? label("  WARN   ", amber) : label("  INFO   ", teal),
                             label(clipped(event.message, l.content - 17))}));
    }
    if (rows.size() == 1)
        rows.push_back(label("No matching events", muted));
    const char* names[] = {"Diagnostics", "Asset diagnostics", "Shader diagnostics",
                           "Material diagnostics", "Package diagnostics"};
    return panel(names[p], rows, 0, teal, editing);
}
} // namespace
Element summary(Dashboard& d) {
    auto l = d.layout;
    using namespace sample;
    Elements blocks;
    int remaining = l.body;
    auto block = [&](std::string name, Elements rows, int height, Color accent = blue) {
        blocks.push_back(panel(name, std::move(rows), height, accent));
        remaining -= height;
        if (!l.small) {
            blocks.push_back(blank());
            --remaining;
        }
    };
    if (d.page == 0) {
        block("Pipeline", pipeline(l), l.roomy ? 10 : 7);
        block("Coverage", coverage(l, {meshes, textures, shaders, bindings, surfaces}),
              l.roomy ? 11 : 8);
    } else {
        const char* titles[] = {"", "Extraction timeline", "Shader execution time",
                                "Material timeline", "Packaging execution time"};
        auto timing = timeline(l, d.page);
        int height = l.roomy ? (d.page == 1 || d.page == 3 ? 10 : 9) : int(timing.size()) + 2;
        block(titles[d.page], std::move(timing), height);
        if (d.page == 1) {
            if (!l.small) {
                Elements lines;
                if (l.roomy)
                    lines.push_back(blank());
                lines.push_back(ends(label(l.roomy ? "Result: complete" : "Complete", green),
                                     hbox({label(totals[1], amber), label(" / ", muted),
                                           label(grouped(errors) + " errors", green)})));
                block("Extraction summary", lines, l.roomy ? 4 : 3, teal);
            }
            block("Extraction results", coverage(l, {meshes, textures, archives}), l.roomy ? 8 : 6);
        } else if (d.page == 2) {
            auto rows = coverage(l, {shaders});
            if (!l.small)
                rows.push_back(blank());
            auto direction = d.reverse ? " ↑" : " ↓";
            rows.push_back(metric(d.by_count ? "Diagnostic category"
                                             : std::string("Diagnostic category") + direction,
                                  d.by_count ? std::string("Records") + direction : "Records",
                                  muted) |
                           size(WIDTH, EQUAL, l.narrow ? 38 : 55));
            for (auto& [cause, count] : d.causes)
                rows.push_back(ends(label(cause), label(std::to_string(count), amber)) |
                               size(WIDTH, EQUAL, l.narrow ? 38 : 55));
            int h = l.roomy ? 15 : l.small ? 10 : 11;
            block("Shader analysis results", rows, h);
        } else if (d.page == 3) {
            Elements rows;
            if (l.roomy)
                rows.push_back(blank());
            rows.push_back(
                metric(bindings.label,
                       std::format("{} / {}    {:.1f}%", grouped(bindings.done),
                                   grouped(bindings.total), 100.0 * bindings.done / bindings.total),
                       amber));
            rows.push_back(bar(l.content, double(bindings.done) / bindings.total, amber));
            rows.push_back(blank());
            auto table = coverage(l, {unresolved[0], unresolved[1], unresolved[2]}, true);
            rows.insert(rows.end(), table.begin(), table.end());
            block("Material resolution", rows, l.roomy ? 13 : 9);
        } else {
            auto rows = coverage(l, {surfaces});
            rows.push_back(blank());
            rows.push_back(ends(label(grouped(surfaces.missing()) + " surfaces omitted", amber),
                                label(grouped(surfaces.total) + " total", muted)));
            rows.push_back(label("Omission details unavailable in preview", muted));
            block("Packaging results", rows, l.roomy ? 11 : 8);
        }
    }
    blocks.push_back(diagnostics(d, remaining));
    return vbox(blocks);
}
} // namespace dashboard
