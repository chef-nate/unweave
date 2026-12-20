#pragma once
#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace dashboard {
enum class Page { overview, assets, shaders, materials, package };
inline constexpr std::array pages{Page::overview, Page::assets, Page::shaders, Page::materials,
                                  Page::package};

struct Phase {
    std::string name;
    double seconds;
    std::string short_name;
    std::vector<std::pair<std::string, std::string>> counts;
};
struct Diagnostic {
    std::string time, message;
    bool warning = false;
    int component = 0;
    bool error = false;
};
enum class Result { complete, partial, running, cancelled, failed, unavailable };
struct Stage {
    double elapsed = 0;
    Result result = Result::unavailable;
    std::string diagnostic_summary;
    std::vector<Phase> phases;
    std::vector<Diagnostic> events;
    std::vector<std::pair<std::string, std::string>> counts;
    bool available() const { return result != Result::unavailable; }
};
struct Coverage {
    std::string label;
    int done = 0, total = 0;
    int missing() const { return total - done; }
    double fraction() const { return total ? double(done) / total : 0; }
};

// Presentation values only. Asset records and their storage stay with the caller.
struct Report {
    std::string activity;
    std::string scope, configuration;
    int workers = 0;
    size_t warnings = 0, errors = 0, material_warnings = 0;
    size_t levels = 0, actors = 0, instances = 0;
    Coverage shaders, bindings, surfaces;
    std::vector<Coverage> unresolved;
    std::vector<std::pair<std::string, std::string>> short_labels;
    std::array<Stage, pages.size()> stages;
    const Stage& operator[](Page page) const { return stages[static_cast<int>(page)]; }
};
} // namespace dashboard
