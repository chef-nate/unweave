#pragma once
#include <dashboard/data.hpp>
#include <dashboard/explorer.hpp>
#include <optional>
#include <unweave/run.hpp>
#include <utility>

namespace dashboard {
enum class Pane {
    views,
    sub,
    filters,
    table,
    logs,
    inspector,
    stats,
    extra,
    timing,
    extraction,
    results,
    count
};
// Informational panes accept pointer focus but stay out of the keyboard cycle.
inline bool pointer_only(Pane pane) {
    return pane == Pane::stats || pane == Pane::extra || pane == Pane::timing ||
           pane == Pane::extraction || pane == Pane::results;
}
enum class Mode { browse, search, rule, help, maps };
enum class Control { field, op, value, count };
struct RuleEditor {
    Rule draft;
    bool adding = false;
    Control control = Control::field;
    int choice = 0;
    std::vector<std::string> options;
};
enum class Workload { map, all, texture, member, audit };
enum class Setting { workload, endpoint, workers, search, mip };
struct Picker {
    Workload workload{};
    Setting focus{};
    unweave::Endpoint endpoint{};
    int workers{};
    std::string hash, texture, mip, error;
    bool map() const { return workload <= Workload::all; }
    bool text() const { return workload != Workload::all && workload != Workload::audit; }
};
struct State {
    State(Report report, Explorer issues);
    Report report;
    std::vector<std::string> maps;
    std::vector<int> matches;
    int choice = 0;
    bool start = false, cancel = false;
    bool discover = false;
    unweave::Request request;
    Picker picker;
    size_t page_count{}, item{};
    int switch_item{};
    std::expected<unweave::Request, std::string> selection() const;
    void match_maps();
    bool running() const { return report[Page::overview].result == Result::running; }
    Explorer issues, other;
    void set_results(Explorer assets, Explorer shaders);
    std::vector<std::pair<std::string, int>> causes;
    Page page = Page::overview;
    bool browsing = false;
    int component = 0, rule = 0, stage = 0, cause = 0;
    bool by_count = true, reverse = false;
    Pane pane = Pane::views;
    std::optional<Pane> hovered;
    Mode mode = Mode::browse;
    std::string query, log_search;
    RuleEditor editor;
    std::vector<int> events;
    Cursor log;
    void show(Page index, bool list = false);
    void filter_events();
    void sort_table(Field field);
    void sort_causes(bool counts);
    bool has_submenu() const {
        return !(browsing && page == Page::assets) && report[page].available() &&
               (page == Page::assets || page == Page::shaders);
    }
    bool has_table() const {
        return browsing ||
               (report[page].available() && (page == Page::overview || page == Page::shaders));
    }
    void focus_content();
    bool focused(Pane p) const {
        return pane == p && (mode == Mode::browse || mode == Mode::search);
    }
};
} // namespace dashboard
