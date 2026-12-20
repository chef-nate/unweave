#pragma once
#include "widgets/style.hpp"
#include <array>
#include <dashboard/explorer.hpp>
namespace dashboard::style {
inline const std::array<std::string, field_count> fields{"Cause", "Origin", "Subject", "Context",
                                                         "Uses"};
inline std::string direction(bool descending) { return descending ? " ↓" : " ↑"; }
inline std::string order(const Explorer& x) {
    return fields[int(x.sort)] + direction(x.descending);
}
inline Element heading(std::string name, bool sorted, bool descending, Box& target, int width = 0) {
    if (sorted)
        name += direction(descending);
    auto title = label(std::move(name), muted);
    return (width ? cell(title, width) : title) | reflect(target);
}
} // namespace dashboard::style
