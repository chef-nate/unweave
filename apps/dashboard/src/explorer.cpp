#include <algorithm>
#include <cctype>
#include <charconv>
#include <dashboard/explorer.hpp>
#include <optional>

namespace dashboard {
namespace {
const std::string& value(const Issue& issue, Field field) {
    switch (field) {
    case Field::cause:
        return issue.cause;
    case Field::origin:
        return issue.origin;
    case Field::context:
        return issue.context;
    default:
        return issue.subject;
    }
}
std::optional<int> number(const std::string& input) {
    int n;
    const auto end = input.data() + input.size();
    auto [ptr, error] = std::from_chars(input.data(), end, n);
    if (error != std::errc{} || ptr != end || n < 0)
        return {};
    return n;
}
} // namespace
bool contains_text(const std::string& value, const std::string& query) {
    return query.empty() || std::ranges::search(value, query, [](unsigned char a, unsigned char b) {
                                return std::tolower(a) == std::tolower(b);
                            }).begin() != value.end();
}
bool Rule::categorical() const { return field == Field::cause || field == Field::origin; }
bool Rule::valid() const {
    if (categorical())
        return !values.empty();
    if (field == Field::uses)
        return number(input).has_value();
    return !input.empty();
}
std::span<const std::string> Rule::operators() const {
    static const std::string categories[]{"is any of", "excludes"};
    static const std::string numeric[]{">=", "<=", "="};
    static const std::string text[]{"contains", "excludes", "is"};
    if (categorical())
        return categories;
    if (field == Field::uses)
        return numeric;
    return text;
}
bool Rule::matches(const Issue& issue) const {
    if (field == Field::uses) {
        auto n = number(input);
        return n && (op == 0 ? issue.uses >= *n : op == 1 ? issue.uses <= *n : issue.uses == *n);
    }
    const auto& text = value(issue, field);
    if (categorical())
        return std::ranges::contains(values, text) != (op == 1);
    return op == 2 ? text == input : contains_text(text, input) != (op == 1);
}
std::vector<std::string> Explorer::choices(Field field) const {
    std::vector<std::string> options;
    for (auto& issue : records) {
        auto& name = value(issue, field);
        if (!std::ranges::contains(options, name))
            options.push_back(name);
    }
    return options;
}
void Explorer::write_csv(std::ostream& stream) const {
    stream << "Subject,Origin,Cause,Context,Uses,Detail,Container,Description,Missing,Operation,"
              "Affected\r\n";
    auto field = [&](const std::string& s) {
        stream.put('"');
        for (char c : s) {
            if (c == '"')
                stream.put('"');
            stream.put(c);
        }
        stream.put('"');
    };
    for (auto index : results) {
        auto& row = records.at(index);
        field(row.subject);
        stream << ',';
        field(row.origin);
        stream << ',';
        field(row.cause);
        stream << ',';
        field(row.context);
        stream << ',' << row.uses;
        for (auto* s : {&row.detail, &row.candidates, &row.reason, &row.missing, &row.operation,
                        &row.affected}) {
            stream << ',';
            field(*s);
        }
        stream << "\r\n";
    }
}
void Explorer::refresh() {
    export_status.clear();
    int previous = count() ? results[cursor.selected] : -1;
    results.clear();
    for (int i = 0; i < static_cast<int>(records.size()); ++i) {
        const auto& r = records[i];
        auto match = [&](const Rule& rule) { return rule.matches(r); };
        if (!rules.empty() &&
            !(any ? std::ranges::any_of(rules, match) : std::ranges::all_of(rules, match)))
            continue;
        if (contains_text(r.subject, search) || contains_text(r.cause, search) ||
            contains_text(r.origin, search) || contains_text(r.context, search) ||
            contains_text(r.detail, search) || contains_text(r.reason, search) ||
            contains_text(r.candidates, search) || contains_text(r.missing, search) ||
            contains_text(r.operation, search) || contains_text(r.affected, search))
            results.push_back(i);
    }
    std::stable_sort(results.begin(), results.end(), [&](int a, int b) {
        if (descending)
            std::swap(a, b);
        if (sort == Field::uses)
            return records[a].uses < records[b].uses;
        return value(records[a], sort) < value(records[b], sort);
    });
    auto it = std::ranges::find(results, previous);
    cursor.selected = it == results.end() ? 0 : static_cast<int>(it - results.begin());
    if (!count())
        inspecting = false;
}
int Cursor::first(int count, int height) const {
    return std::clamp(top, std::max(0, selected - height + 1),
                      std::min(selected, std::max(0, count - height)));
}
void Cursor::scroll(int offset, int count, int height) {
    top = std::clamp(first(count, height) + offset, 0, std::max(0, count - height));
    move(offset, count, height);
}
void Cursor::move(int offset, int count, int height) {
    selected = std::clamp(selected + offset, 0, std::max(0, count - 1));
    top = first(count, height);
}
} // namespace dashboard
