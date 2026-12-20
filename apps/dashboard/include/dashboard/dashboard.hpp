#pragma once
#include <dashboard/view.hpp>

namespace dashboard {
struct Dashboard {
    explicit Dashboard(State initial) : state(std::move(initial)) {}
    // FTXUI inputs refer to strings owned by this instance.
    Dashboard(const Dashboard&) = delete;
    Dashboard& operator=(const Dashboard&) = delete;
    State state;
    Targets hit;
    Layout layout{0, 0};
    void open_picker();
    bool handle(ftxui::Event event);
    ftxui::Element render(Layout size);

  private:
    ftxui::Component input;
    void focus_setting(Setting);
    bool picker_event(ftxui::Event);
    void edit_rule(bool add);
    bool mouse(ftxui::Event event);
    void navigate(ftxui::Event event);
    void select_row(int step);
    void activate();
    void edit(std::string& text);
    void set_field(Rule next);
    bool editor(ftxui::Event event);
};
} // namespace dashboard
