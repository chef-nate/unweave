#pragma once
#include <array>
#include <ftxui/screen/color.hpp>
namespace dashboard::style {
using ftxui::Color;
inline Color rgb(unsigned n) { return Color::RGB(n >> 16, (n >> 8) & 255, n & 255); }
inline const Color background = rgb(0x1c2030), fg = rgb(0xd6dbea), muted = rgb(0x8993ac),
                   outline = rgb(0x56617a), hover_outline = rgb(0x707f9e), active = rgb(0x8da8dc),
                   primary = rgb(0x8db8f6), secondary = rgb(0xbba9ed), info = rgb(0x8bd5ca),
                   success = rgb(0xa6d9a2), warning = rgb(0xedc486), failure = rgb(0xea9a9c),
                   track = rgb(0x353d54);
inline const Color selection = primary, disabled = muted;
inline const std::array series{primary, secondary, info, warning};
} // namespace dashboard::style
