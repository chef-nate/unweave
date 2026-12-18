#pragma once
#include "explorer.hpp"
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
enum class Pane { views, sub, filters, table };
enum class Mode { browse, search, rule, help, export_view };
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
    ftxui::Box rows;
    bool json = false;

    void edit(std::string& text);
    void set_field(Rule next);
    void show(int index, bool list = false);
    bool editor(ftxui::Event event);
    bool handle(ftxui::Event event);
    ftxui::Element render(Layout size);
};
} // namespace dashboard
