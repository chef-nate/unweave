#include <dashboard/dashboard.hpp>
#include <dashboard/sample.hpp>
#include <dashboard/widgets/style.hpp>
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
Elements pipeline(Dashboard& d) {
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
    const char* stages[] = {"Asset extraction", "Shader analysis", "Material resolution",
                            "Packaging"};
    for (int i = 0; i < 4; i++) {
        double t = sample::elapsed[i + 1];
        stages_list.push_back(
            hbox({cell(label(stages[i], d.focused(Pane::table) && i == d.stage ? blue : fg,
                             i == d.stage && d.focused(Pane::table)),
                       name),
                  cell(label(i < 2 ? "Complete" : "Partial", i < 2 ? green : amber), result),
                  cell(label(seconds(t)), 7, true), text("  "),
                  bar(width, t / sample::elapsed[1], series[i])}));
    }
    rows.push_back(vbox(stages_list) | reflect(d.hit.summary_rows));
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
    d.log_capacity = std::max(1, height - 3);
    d.log_top = std::clamp(d.log_top, std::max(0, d.log_row - d.log_capacity + 1),
                           std::min(d.log_row, std::max(0, int(d.events.size()) - d.log_capacity)));
    int first = d.log_top;
    auto total = std::string(sample::totals[p]);
    if (int(d.events.size()) > d.log_capacity)
        total = std::format("{} / {}  ", d.log_row + 1, d.events.size()) + total;
    Elements rows{ends(hbox({label("/ Filter: ", muted), query}) | flex | reflect(d.hit.search),
                       label(total, amber))};
    Elements visible;
    for (int i = first; i < std::min(first + d.log_capacity, int(d.events.size())); ++i) {
        auto& event = sample::events[p][d.events[i]];
        bool selected = d.focused(Pane::logs) && i == d.log_row;
        visible.push_back(
            hbox({label(event.time, selected ? blue : muted, selected),
                  event.warning ? label("  WARN   ", amber) : label("  INFO   ", teal),
                  label(clipped(event.message, l.content - 17), selected ? blue : fg)}));
    }
    if (visible.empty())
        rows.push_back(label("No matching events", muted));
    else
        rows.push_back(vbox(visible) | reflect(d.hit.log_rows));
    const char* names[] = {"Diagnostics", "Asset diagnostics", "Shader diagnostics",
                           "Material diagnostics", "Package diagnostics"};
    return panel(names[p], rows, 0, teal, d.focused(Pane::logs)) | reflect(d.hit.logs);
}
} // namespace
Element summary(Dashboard& d) {
    auto l = d.layout;
    using namespace sample;
    Elements blocks;
    int remaining = l.body;
    auto block = [&](std::string name, Elements rows, int height, bool table = false,
                     Color accent = blue) {
        auto widget = panel(name, std::move(rows), height, accent, table && d.focused(Pane::table));
        if (table)
            widget |= reflect(d.hit.table);
        blocks.push_back(widget);
        remaining -= height;
        if (!l.small) {
            blocks.push_back(blank());
            --remaining;
        }
    };
    if (d.page == 0) {
        block("Pipeline", pipeline(d), l.roomy ? 10 : 7, true);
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
                block("Extraction summary", lines, l.roomy ? 4 : 3, false, teal);
            }
            block("Extraction results", coverage(l, {meshes, textures, archives}), l.roomy ? 8 : 6);
        } else if (d.page == 2) {
            auto rows = coverage(l, {shaders});
            if (!l.small)
                rows.push_back(blank());
            auto direction = d.reverse ? " ↑" : " ↓";
            auto width = size(WIDTH, EQUAL, l.narrow ? 38 : 55);
            rows.push_back(
                ends(label(std::string("Diagnostic category") + (d.by_count ? "" : direction),
                           muted) |
                         reflect(d.hit.name),
                     label(std::string("Records") + (d.by_count ? direction : ""), muted) |
                         reflect(d.hit.count)) |
                width);
            Elements list;
            for (auto& [cause, count] : d.causes) {
                bool selected = d.focused(Pane::table) && int(list.size()) == d.cause;
                list.push_back(ends(label(cause, selected ? blue : fg, selected),
                                    label(std::to_string(count), amber)) |
                               width);
            }
            rows.push_back(vbox(list) | reflect(d.hit.summary_rows));
            int h = l.roomy ? 15 : l.small ? 10 : 11;
            block("Shader analysis results", rows, h, true);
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
