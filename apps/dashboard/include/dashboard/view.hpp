#pragma once
#include <dashboard/layout.hpp>
#include <dashboard/state.hpp>
#include <dashboard/widgets/theme.hpp>
#include <deque>
#include <ftxui/component/component.hpp>
#include <ftxui/component/component_base.hpp>
#include <ftxui/component/event.hpp>

namespace dashboard {
// Rebuilt by each render. reflect() holds references until FTXUI lays out the frame.
struct Targets {
    using Box = ftxui::Box;
    std::array<Box, int(Pane::count)> panels;
    Box& panel(Pane pane) { return panels[int(pane)]; }
    Box rows, search, log_rows, summary_rows, name, count;
    Box dialog, value, picker_text, mip;
    std::array<Box, 3> settings, back;
    int first_choice{};
    std::array<Box, dashboard::pages.size()> pages;
    std::array<Box, field_count> columns;
    std::vector<Box> components;
    int log_capacity = 1;
    std::vector<Box> choices;
    std::array<Box, int(Control::value)> selectors, previous;
    std::deque<std::pair<Box, int>> rules;
    int background = 0;
    std::deque<std::pair<Box, ftxui::Event>> shortcuts;
    ftxui::Element link(ftxui::Element element, ftxui::Event key) {
        auto& item = shortcuts.emplace_back(Box{}, std::move(key));
        return element | ftxui::reflect(item.first);
    }
};

struct View {
    const State& state;
    const Layout& layout;
    Targets& hit;
    const ftxui::Component& input;
    ftxui::Element panel(Pane pane, std::string title, ftxui::Elements rows, int height = 0,
                         ftxui::Color tone = style::primary) const;
};
} // namespace dashboard
