#pragma once
#include <dashboard/explorer.hpp>
#include <array>
#include <deque>
#include <ftxui/component/component.hpp>
#include <ftxui/component/component_base.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/screen/terminal.hpp>

namespace dashboard {
struct Layout {
    int width, height;
    bool narrow = width < 120;
    bool roomy = !narrow && height >= 44;
    bool small = height < 30;
    int side = narrow ? 19 : 29;
    int gap = narrow ? 1 : 2;
    int content = width - side - gap - 8;
    int pad = height >= 44 ? 1 : 0;
    int body = height - 4 - pad - roomy;
    int inspector = roomy ? 12 : content < 86 ? 11 : 10;
    int capacity(bool open) const { return body - (roomy ? 7 : 6) - (open ? inspector + 1 : 0); }
    bool fits() const { return width >= 80 && height >= 24; }
};
enum class Pane { views, sub, filters, table, logs, inspector };
enum class Mode { browse, search, rule, help, export_view };
// Rebuilt by each render. reflect() holds references until FTXUI lays out the frame.
struct Targets {
    using Box = ftxui::Box;
    Box views, sub, filters, table, logs, inspector;
    Box rows, search, log_rows, summary_rows, name, count;
    Box dialog, csv, json, value;
    std::array<Box, 5> pages, components, columns;
    std::vector<Box> choices;
    std::array<Box, 2> selectors, previous;
    std::deque<std::pair<Box, int>> rules;
    int background = 0;
    std::deque<std::pair<Box, ftxui::Event>> shortcuts;
    ftxui::Element link(ftxui::Element element, ftxui::Event key) {
        auto& item = shortcuts.emplace_back(Box{}, std::move(key));
        return element | ftxui::reflect(item.first);
    }
};
struct Dashboard {
    Dashboard();
    Explorer issues;
    std::vector<std::pair<std::string, int>> causes;
    int page = 0, component = 0, rule = 0;
    bool browsing = false;
    bool by_count = true, reverse = false;
    Pane pane = Pane::views;
    Mode mode = Mode::browse;
    Layout layout{0, 0};
    std::string query, log_search;
    Rule draft;
    bool adding = false;
    int control = 0, choice = 0;
    std::vector<std::string> options;
    ftxui::Component input;
    Targets hit;
    bool json = false;
    int stage = 0, cause = 0, log_row = 0;
    int log_capacity = 1, log_top = 0;
    std::vector<int> events;
    void filter_events();
    void edit_rule(bool add);
    bool mouse(ftxui::Event event);
    void navigate(ftxui::Event event);
    void sort_table(Field field);
    void sort_causes(bool counts);
    void select_row(int step);
    void activate();
    void focus_content();
    bool focused(Pane p) const {
        return pane == p && (mode == Mode::browse || mode == Mode::search);
    }

    void edit(std::string& text);
    void set_field(Rule next);
    void show(int index, bool list = false);
    bool editor(ftxui::Event event);
    bool handle(ftxui::Event event);
    ftxui::Element render(Layout size);
};
} // namespace dashboard
