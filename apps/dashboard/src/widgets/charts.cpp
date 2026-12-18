#include <algorithm>
#include <cmath>
#include <dashboard/widgets/charts.hpp>
#include <dashboard/widgets/report.hpp>
namespace dashboard {
using namespace style;
Element bar(int width, double ratio, Color c) {
    if (width <= 0)
        return blank();
    ratio = std::clamp(ratio, 0., 1.);
    int n = std::lround(width * ratio);
    if (ratio < 1)
        n = std::min(n, width - 1);
    return hbox({label(repeat("━", n), c), label(repeat("━", width - n), track)});
}
template <class Range> static Elements coverage_rows(Layout l, const Range& data, bool share) {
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
    for (const Coverage& item : data) {
        const auto& [category, n, total] = item;
        double fraction = item.fraction();
        Color c = fraction >= .99 ? success : warning;
        rows.push_back(hbox(
            {cell(label(category), name),
             cell(label(share ? grouped(n) : grouped(n) + " / " + grouped(total)), number, true),
             text("  "), bar(width, fraction, c),
             cell(label(percentage(fraction), c), ratio, true)}));
    }
    return rows;
}
Elements coverage(Layout l, std::initializer_list<std::reference_wrapper<const Coverage>> data) {
    return coverage_rows(l, data, false);
}
Elements unresolved_share(Layout l, std::span<const Coverage> data) {
    return coverage_rows(l, data, true);
}
Elements timeline(Layout l, const Stage& stage, Color tone) {
    const auto& phases = stage.phases;
    bool split = !phases.empty() && stage.elapsed > 0;
    double elapsed = stage.elapsed;
    int w = l.content;
    Elements lines;
    if (l.roomy)
        lines.push_back(blank());
    lines.push_back(
        ends(hbox({label("Elapsed ", muted), label(std::format("{:.2f} s", elapsed), info, true)}),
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
            int tick = last ? w : std::lround((w - 1) * std::clamp(sum / elapsed, 0., 1.));
            // Adjacent phases can round to the same cell.
            if (tick < start)
                continue;
            graph.push_back(label(repeat("━", tick - start), series[i % std::size(series)]));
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
        lines.push_back(hbox(std::move(graph)));
        lines.push_back(label(scale, muted));
        if (l.roomy)
            lines.push_back(blank());
        int columns = w >= 104 || l.roomy ? 4 : 2;
        for (int i = 0; i < int(phases.size()); i++) {
            auto name =
                label(std::string("━ ") + phases[i].name, series[i % std::size(series)], true);
            auto time = label(seconds(phases[i].seconds), muted);
            legend.push_back(cell(l.roomy ? vbox({name, hbox({text("  "), time})})
                                          : hbox({name, text(" "), time}),
                                  w / columns));
            if (int(legend.size()) == columns || i + 1 == int(phases.size())) {
                lines.push_back(hbox(legend));
                legend.clear();
            }
        }
    } else {
        lines.push_back(bar(w, 1, tone));
        lines.push_back(metric("0s", seconds(elapsed), muted));
        if (l.roomy) {
            lines.push_back(blank());
            lines.push_back(
                label("Component timings appear here when reported by the pipeline.", muted));
        }
    }
    return lines;
}
} // namespace dashboard
