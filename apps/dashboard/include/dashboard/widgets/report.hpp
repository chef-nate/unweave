#pragma once
#include <dashboard/data.hpp>
#include <dashboard/widgets/style.hpp>
namespace dashboard::style {
inline std::string seconds(double n) { return std::format("{:.2f}s", n); }
inline Color result_color(Result value) { return value == Result::complete ? success : warning; }
inline Element result_label(Result value, bool compact = false) {
    return label(value == Result::partial ? "Partial"
                 : compact                ? "Done"
                                          : "Complete",
                 result_color(value));
}
inline std::string result_text(Result value) {
    return value == Result::complete ? "complete" : "partial";
}
inline std::string percentage(double fraction) { return std::format("{:.1f}%", 100 * fraction); }
inline Color error_color(int count) { return count ? failure : success; }
} // namespace dashboard::style
