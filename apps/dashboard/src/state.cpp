#include <algorithm>
#include <dashboard/state.hpp>
#include <functional>
#include <map>
namespace dashboard {
State::State(Report data, Explorer list) : report(std::move(data)), issues(std::move(list)) {
    issues.refresh();
    filter_events();
    std::map<std::string, int> counts;
    for (const auto& issue : issues.records)
        ++counts[issue.cause];
    causes.assign(counts.begin(), counts.end());
    std::ranges::stable_sort(causes, std::greater{}, &std::pair<std::string, int>::second);
}
void State::match_maps() {
    matches.clear();
    choice = 0;
    for (int i = 0; i < int(maps.size()); ++i)
        if (contains_text(maps[i], query))
            matches.push_back(i);
}
void State::set_results(Explorer assets, Explorer shaders) {
    issues = std::move(assets);
    other = std::move(shaders);
    if (page == Page::shaders && other.shaders)
        std::swap(issues, other);
    cause = rule = 0;
    causes.clear();
}
void State::show(Page index, bool list) {
    if ((index == Page::shaders && other.shaders) || (index != Page::shaders && issues.shaders)) {
        std::swap(issues, other);
        rule = 0;
    }
    page = index;
    browsing = list && !running() && (!page_count || item) && report[page].available() &&
               (page == Page::shaders ||
                (page == Page::assets && issues.extraction && !issues.records.empty()));
    pane = browsing ? Pane::table : Pane::views;
    log_search.clear();
    filter_events();
}
void State::filter_events() {
    events.clear();
    log = {};
    if (!report[page].available())
        return;
    const auto& all = report[page].events;
    for (int i = 0; i < int(all.size()); ++i) {
        if (page == Page::assets && component && all[i].component != component)
            continue;
        auto& item = all[i];
        if (contains_text(item.message, log_search) ||
            contains_text(item.error     ? "ERROR"
                          : item.warning ? "WARN"
                                         : "INFO",
                          log_search) ||
            contains_text(item.time, log_search))
            events.push_back(i);
    }
}

void State::sort_table(Field field) {
    issues.descending = field == issues.sort ? !issues.descending : field == Field::uses;
    issues.sort = field;
    issues.refresh();
}
void State::sort_causes(bool counts) {
    if (causes.empty())
        return;
    reverse = counts == by_count ? !reverse : !counts;
    by_count = counts;
    auto selected = causes[cause].first;
    std::ranges::sort(causes, [&](const auto& a, const auto& b) {
        auto order = by_count ? a.second <=> b.second : a.first <=> b.first;
        return reverse ? order < 0 : order > 0;
    });
    cause =
        std::ranges::find(causes, selected, &std::pair<std::string, int>::first) - causes.begin();
}

void State::focus_content() { pane = has_table() ? Pane::table : Pane::logs; }

} // namespace dashboard
