#pragma once
#include <dashboard/data.hpp>
#include <dashboard/widgets/style.hpp>
namespace dashboard::style {
inline std::string seconds(double n) { return std::format("{:.2f}s", n); }
inline Color result_color(Result value) {
    switch (value) {
    case Result::failed:
        return failure;
    case Result::unavailable:
        return disabled;
    case Result::running:
        return info;
    case Result::complete:
        return success;
    default:
        return warning;
    }
}
inline std::string result_text(Result value) {
    constexpr std::array names{"Complete",  "Partial", "Running",
                               "Cancelled", "Failed",  "Unavailable"};
    return names[int(value)];
}
inline Element result_label(Result value, bool compact = false) {
    return label(compact && value == Result::unavailable ? "N/A"
                 : compact && value == Result::complete  ? "Done"
                                                         : result_text(value),
                 result_color(value));
}
inline std::string percentage(double fraction) { return std::format("{:.1f}%", 100 * fraction); }
inline Color error_color(size_t count) { return count ? failure : success; }
} // namespace dashboard::style
