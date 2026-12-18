#pragma once
#include <dashboard/data.hpp>
#include <dashboard/explorer.hpp>

namespace dashboard {
enum class Pane { views, sub, filters, table, logs, inspector };
enum class Mode { browse, search, rule, help, export_view };
struct RuleEditor {
    Rule draft;
    bool adding = false;
    int control = 0, choice = 0;
    std::vector<std::string> options;
};
struct State {
    State(Report report, Explorer issues);
    Report report;
    Explorer issues;
    std::vector<std::pair<std::string, int>> causes;
    Page page = Page::overview;
    bool browsing = false;
    int component = 0, rule = 0, stage = 0, cause = 0;
    bool by_count = true, reverse = false;
    Pane pane = Pane::views;
    Mode mode = Mode::browse;
    std::string query, log_search;
    RuleEditor editor;
    bool json = false;
    std::vector<int> events;
    Cursor log;
    void show(Page index, bool list = false);
    void filter_events();
    void sort_table(Field field);
    void sort_causes(bool counts);
    void focus_content();
    bool focused(Pane p) const {
        return pane == p && (mode == Mode::browse || mode == Mode::search);
    }
};
} // namespace dashboard
