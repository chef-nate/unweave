#pragma once
#include <dashboard/data.hpp>
#include <dashboard/layout.hpp>
#include <ftxui/dom/elements.hpp>
#include <functional>
#include <initializer_list>
#include <span>
namespace dashboard {
ftxui::Element bar(int width, double ratio, ftxui::Color tone);
ftxui::Elements coverage(Layout layout,
                         std::initializer_list<std::reference_wrapper<const Coverage>> data);
ftxui::Elements unresolved_share(Layout layout, std::span<const Coverage> data);
ftxui::Elements timeline(Layout layout, const Stage& stage, ftxui::Color tone);
} // namespace dashboard
