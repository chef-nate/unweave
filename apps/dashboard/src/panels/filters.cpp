#include <algorithm>
#include <dashboard/panels.hpp>
#include <dashboard/widgets/style.hpp>
#include <dashboard/widgets/table.hpp>

namespace dashboard {
using namespace style;
Element filters(View d, int h) {
    auto& x = d.state.issues;
    int w = d.layout.side - 4;
    bool full = !d.layout.narrow && h >= 17;
    Elements lines;
    auto count = std::format("{} / {}", x.count(), x.records.size());

    if (!d.layout.narrow)
        lines.push_back(
            ends(hbox({label("Match ‹ ", muted), label(x.any ? "Any" : "All", primary, true),
                       label(" ▾ ›", muted)}),
                 label(count, warning)));
    else {
        lines.push_back(label(x.any ? "Any (OR) ▾" : "All (AND) ▾", primary, true));
        lines.push_back(label(count + " matches", warning));
    }
    lines.front() = d.hit.link(lines.front(), Event::Character("m"));
    if (full)
        lines.push_back(blank());
    // Reserve the prompt and, when space permits, the clear shortcut.
    int available = h - 3 - int(lines.size()) - (h >= 10);
    auto cost = [&](const Rule& r) {
        if (r.field == Field::uses)
            return 1;
        return r.categorical() && r.values.size() > 1 && h >= 14 ? 3 : 2;
    };
    int first = d.state.rule;
    if (!x.rules.empty()) {
        int budget = available - cost(x.rules[first]);
        while (first > 0 && budget >= cost(x.rules[first - 1]) + full) {
            budget -= cost(x.rules[--first]) + full;
        }
    }
    if (x.rules.empty())
        lines.push_back(label("No rules", muted));
    for (int i = first; i < int(x.rules.size()); i++) {
        auto& r = x.rules[i];
        int needed = cost(r) + (i > first && full);
        if (needed > available)
            break;
        available -= needed;
        if (full && i > first)
            lines.push_back(label(repeat("─", w), track));
        auto begin = lines.size();
        bool current = i == d.state.rule;
        std::string name = fields[int(r.field)];
        std::string op = r.operators()[r.op];
        if (!full && r.categorical())
            op = r.op ? "exclude" : std::format("({})", r.values.size());
        auto title = marker(name, current);
        if (r.field == Field::uses)
            op += " " + r.input;
        lines.push_back(ends(title, label(clipped(op, w - 3 - name.size()), muted)));
        if (r.categorical()) {
            int n = cost(r) - 1;
            for (int j = 0; j < n; ++j) {
                auto s = r.values[j];
                if (d.layout.narrow)
                    for (const auto& [name, abbreviation] : d.state.report.short_labels)
                        if (s == name) {
                            s = abbreviation;
                            break;
                        }
                if (j == n - 1 && n < int(r.values.size()))
                    s = clipped(s, w - 5) + " +" + std::to_string(r.values.size() - n);
                lines.push_back(label(d.layout.narrow ? clipped(s, w) : "  " + clipped(s, w - 2)));
            }
        } else if (r.field != Field::uses)
            lines.push_back(label("  " + clipped(r.input, w - 2)));
        for (auto j = begin; j < lines.size(); ++j)
            lines[j] |= reflect(d.hit.rules.emplace_back(Box{}, i).first);
    }
    if (full && int(lines.size()) < h - 4)
        lines.push_back(blank());
    lines.push_back(ends(d.hit.link(label("+ Add rule", primary, true), Event::Character("+")),
                         !d.layout.narrow && !x.rules.empty()
                             ? d.hit.link(label("Del Remove", muted), Event::Delete)
                             : blank()));
    lines.push_back(filler());
    if (h >= 10)
        lines.push_back(d.hit.link(label("c Clear all", muted), Event::Character("c")));
    return d.panel(Pane::filters, "Filters", std::move(lines), 0, secondary);
}
} // namespace dashboard
