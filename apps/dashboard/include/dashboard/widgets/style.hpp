#pragma once
#include <format>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/string.hpp>

namespace dashboard::style {
using namespace ftxui;
inline Color rgb(unsigned n) { return Color::RGB(n >> 16, (n >> 8) & 255, n & 255); }
inline const Color background = rgb(0x1c2030), fg = rgb(0xd6dbea), muted = rgb(0x8993ac),
                   outline = rgb(0x56617a), active = rgb(0x8da8dc), blue = rgb(0x8db8f6),
                   purple = rgb(0xbba9ed), teal = rgb(0x8bd5ca), green = rgb(0xa6d9a2),
                   amber = rgb(0xedc486), red = rgb(0xea9a9c), track = rgb(0x353d54);
inline std::string grouped(int n) {
    return n >= 1000 ? std::format("{},{:03}", grouped(n / 1000), n % 1000) : std::to_string(n);
}
inline Element label(std::string s, Color c = fg, bool strong = false) {
    auto t = text(std::move(s)) | color(c);
    return strong ? t | bold : t;
}
inline Element blank() { return text(""); }
inline Element ends(Element left, Element right) { return hbox({left, filler(), right}); }
inline Element metric(std::string name, std::string value, Color c = fg) {
    return ends(label(name, muted), label(value, c));
}
inline Element cell(Element e, int width, bool right = false) {
    return (right ? hbox({filler(), e}) : hbox({e, filler()})) | size(WIDTH, EQUAL, width);
}
inline Element panel(std::string name, Elements lines, int height = 0, Color accent = blue,
                     bool focused = false) {
    auto body = hbox({text(" "), vbox(std::move(lines)) | flex, text(" ")});
    auto title =
        hbox({text("─"), label(focused ? " › " + name + " " : " " + name + " ", accent, true)});
    auto p = window(title, body, LIGHT) | color(focused ? active : outline);
    return height ? p | size(HEIGHT, EQUAL, height) : p | flex;
}
inline Element marker(std::string name, bool selected) {
    return label((selected ? "› " : "  ") + name, selected ? blue : fg, selected);
}
inline std::string repeat(const char* glyph, int n) {
    std::string s;
    for (int i = 0; i < n; ++i)
        s += glyph;
    return s;
}
inline std::string clipped(const std::string& s, int width) {
    if (string_width(s) <= width)
        return s;
    std::string out;
    for (auto& g : Utf8ToGlyphs(s)) {
        int w = string_width(g);
        if (w >= width)
            break;
        width -= w;
        out += g;
    }
    return out + "…";
}
} // namespace dashboard::style
