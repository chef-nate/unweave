#pragma once
#include <cstddef>
#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace dashboard {
enum class Field { cause, origin, subject, context, uses, count };
inline constexpr int field_count = int(Field::count);
struct Issue {
    std::string subject, origin, cause, context;
    size_t uses{};
    std::string detail, candidates, reason, missing, operation, affected;
};
struct Rule {
    Field field{};
    int op{};
    std::vector<std::string> values{};
    std::string input{};
    bool categorical() const;
    bool valid() const;
    bool matches(const Issue&) const;
    std::span<const std::string> operators() const;
};

struct Cursor {
    int selected = 0, top = 0;
    int first(int count, int height) const;
    void move(int offset, int count, int height);
    void scroll(int offset, int count, int height);
};
struct Explorer {
    std::vector<Issue> records;
    std::vector<Rule> rules;
    std::string search;
    bool any = false;
    Field sort = Field::uses;
    bool descending = true;
    std::vector<int> results;
    Cursor cursor;
    bool inspecting = false;

    bool extraction = false, shaders = false;
    std::string export_status;
    void write_csv(std::ostream&) const;
    void refresh();
    int count() const { return static_cast<int>(results.size()); }
    std::vector<std::string> choices(Field field) const;
};
bool contains_text(const std::string& value, const std::string& query);
} // namespace dashboard
