#include "dashboard.hpp"
#include "sample.hpp"
#include <algorithm>

namespace dashboard {
using namespace ftxui;
Dashboard::Dashboard() : issues(sample::issues()) {
    for (auto& cause : issues.choices(Field::cause))
        causes.emplace_back(cause, std::ranges::count(issues.records, cause, &Issue::cause));
}
void Dashboard::show(int index, bool list) {
    page = index;
    browsing = list;
    pane = list ? Pane::table : Pane::views;
    log_search.clear();
}
void Dashboard::edit(std::string& text) {
    InputOption style;
    style.multiline = false;
    style.cursor_position = static_cast<int>(text.size());
    style.transform = [](InputState state) { return state.element; };
    input = Input(&text, "", style);
}
void Dashboard::set_field(Rule next) {
    draft = std::move(next);
    choice = 0;
    if (draft.categorical())
        options = issues.choices(draft.field);
    else
        edit(draft.input);
}
bool Dashboard::editor(Event e) {
    if (e == Event::Escape) {
        mode = Mode::browse;
        return true;
    }
    if (mode == Mode::help) {
        if (e == Event::Character("?") || e == Event::Return || e == Event::Character("q"))
            mode = Mode::browse;
        return true;
    }
    if (mode == Mode::export_view) {
        if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::Tab ||
            e == Event::TabReverse)
            json = !json;
        return true;
    }
    if (mode == Mode::search) {
        if (e == Event::Return) {
            if (browsing) {
                issues.search = query;
                issues.refresh();
            } else
                log_search = query;
            mode = Mode::browse;
        } else
            input->OnEvent(e);
        return true;
    }
    int delta = (e == Event::ArrowRight || e == Event::ArrowDown || e == Event::Tab) ? 1 : -1;
    if (e == Event::Return) {
        if (!draft.valid()) {
            control = 2;
            return true;
        }
        if (adding) {
            rule = issues.rules.size();
            issues.rules.push_back(draft);
        } else
            issues.rules[rule] = draft;
        issues.refresh();
        mode = Mode::browse;
    } else if (e == Event::Tab || e == Event::TabReverse)
        control = (control + delta + 3) % 3;
    else if (e == Event::ArrowUp || e == Event::ArrowDown) {
        if (control == 2 && draft.categorical() && choice + delta >= 0 &&
            choice + delta < int(options.size()))
            choice += delta;
        else
            control = (control + delta + 3) % 3;
    } else if (control == 2) {
        if (!draft.categorical())
            input->OnEvent(e);
        else if (e == Event::Character(" ")) {
            auto& v = options[choice];
            if (!std::erase(draft.values, v))
                draft.values.push_back(v);
        }
    } else if (e == Event::ArrowLeft || e == Event::ArrowRight) {
        if (control == 0)
            set_field({Field((int(draft.field) + delta + 5) % 5)});
        else {
            int n = draft.operators().size();
            draft.op = (draft.op + delta + n) % n;
        }
    }
    return true;
}
bool Dashboard::handle(Event e) {
    if (!layout.fits())
        return false;
    if (mode != Mode::browse)
        return editor(e);
    auto& x = issues;
    int height = layout.capacity(x.inspecting);
    int step = (e == Event::ArrowDown) - (e == Event::ArrowUp);
    if (e.is_mouse()) {
        auto m = e.mouse();
        if (!browsing || !rows.Contain(m.x, m.y) || m.motion != Mouse::Pressed)
            return false;
        pane = Pane::table;
        if (m.button == Mouse::Left) {
            int pos = x.first(height) + m.y - rows.y_min;
            if (pos < x.count()) {
                x.move(pos - x.selected, height);
                x.inspecting = true;
            }
        } else if (m.button == Mouse::WheelDown || m.button == Mouse::WheelUp)
            x.move(m.button == Mouse::WheelDown ? 3 : -3, height);
        return true;
    }
    if (e == Event::Character("?"))
        mode = Mode::help;
    else if (e == Event::Character("/")) {
        mode = Mode::search;
        query = browsing ? x.search : log_search;
        edit(query);
    } else if (e == Event::Character("i"))
        show(2, true);
    else if (e == Event::Character("v"))
        pane = Pane::views;
    else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' &&
             e.character()[0] <= '5')
        show(e.character()[0] - '1');
    else if (e == Event::Tab || e == Event::TabReverse) {
        int n = browsing ? 4 : (page == 1 || page == 2) ? 2 : 1;
        pane = Pane((int(pane) + (e == Event::Tab ? 1 : n - 1)) % n);
    } else if (e == Event::Escape) {
        if (browsing && x.inspecting)
            x.inspecting = false;
        else if (browsing)
            show(2);
        else
            pane = Pane::views;
    } else if (step && pane == Pane::views)
        show(std::clamp(page + step, 0, 4));
    else if (pane == Pane::sub && page == 1 && step)
        component = std::clamp(component + step, 0, 4);
    else if (page == 2 && pane == Pane::sub && (step || e == Event::Return)) {
        bool list = step ? step > 0 : !browsing;
        show(2, list);
    } else if (!browsing) {
        if (e == Event::Character("c"))
            log_search.clear();
        if (page == 2 && (e == Event::Character("s") || e == Event::Character("S"))) {
            if (e == Event::Character("s")) {
                by_count = !by_count;
                reverse = !by_count;
            } else
                reverse = !reverse;
            std::ranges::sort(causes, [&](const auto& a, const auto& b) {
                return reverse ? (by_count ? a.second < b.second : a.first < b.first)
                               : (by_count ? a.second > b.second : a.first > b.first);
            });
        }
        if (e == Event::Return) {
            if (page == 2)
                show(2, true);
            else if (page == 0)
                show(3);
            else if (page == 1)
                pane = pane == Pane::sub ? Pane::views : Pane::sub;
        }
    } else if (pane == Pane::views && e == Event::Return)
        show(page);
    else if (e == Event::Character("f"))
        pane = Pane::filters;
    else if (e == Event::Character("e") && x.count())
        mode = Mode::export_view;
    else if (e == Event::Character("s") || e == Event::Character("S")) {
        if (e == Event::Character("S"))
            x.descending = !x.descending;
        else {
            x.sort = Field((int(x.sort) + 1) % 5);
            x.descending = x.sort == Field::uses;
        }
        x.refresh();
    } else if (e == Event::Character("c")) {
        x.rules.clear();
        x.any = false;
        x.search.clear();
        rule = 0;
        x.refresh();
    } else if (e == Event::Character("m") ||
               (pane == Pane::filters && (e == Event::ArrowLeft || e == Event::ArrowRight))) {
        x.any = !x.any;
        x.refresh();
    } else if (e == Event::Character("+") || e == Event::Character("a") ||
               (pane == Pane::filters && e == Event::Return)) {
        adding = e != Event::Return || x.rules.empty();
        set_field(adding ? Rule{} : x.rules[rule]);
        control = 0;
        mode = Mode::rule;
    } else if (pane == Pane::filters && e == Event::Delete && !x.rules.empty()) {
        x.rules.erase(x.rules.begin() + rule);
        rule = std::max(0, std::min(rule, int(x.rules.size()) - 1));
        x.refresh();
    } else if (pane == Pane::filters && step)
        rule = std::clamp(rule + step, 0, std::max(0, int(x.rules.size()) - 1));
    else if ((e == Event::Character("d") || e == Event::Return) && x.count()) {
        x.inspecting = !x.inspecting;
        pane = Pane::table;
    } else if (pane == Pane::table) {
        if (e == Event::Home || e == Event::End)
            step = e == Event::Home ? -x.count() : x.count();
        if (e == Event::PageDown || e == Event::PageUp)
            step = e == Event::PageDown ? height : -height;
        if (step)
            x.move(step, height);
    }
    return true;
}
} // namespace dashboard
