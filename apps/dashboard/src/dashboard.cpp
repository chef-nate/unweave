#include <dashboard/dashboard.hpp>
#include <dashboard/sample.hpp>
#include <algorithm>

namespace dashboard {
using namespace ftxui;
Dashboard::Dashboard() : issues(sample::issues()) {
    filter_events();
    for (auto& cause : issues.choices(Field::cause))
        causes.emplace_back(cause, std::ranges::count(issues.records, cause, &Issue::cause));
}
void Dashboard::show(int index, bool list) {
    page = index;
    browsing = list;
    pane = list ? Pane::table : Pane::views;
    log_search.clear();
    filter_events();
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
            } else {
                log_search = query;
                filter_events();
            }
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
        if (control == 2 && draft.categorical() && (choice > 0 || delta > 0))
            choice = std::min(choice + delta, int(options.size()) - 1);
        else
            control = std::clamp(control + delta, 0, 2);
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
void Dashboard::filter_events() {
    events.clear();
    log_row = log_top = 0;
    const auto& all = sample::events[page];
    for (int i = 0; i < int(all.size()); ++i) {
        if (page == 1 && component && component != i + 1)
            continue;
        auto& item = all[i];
        if (contains_text(item.message, log_search) ||
            contains_text(item.warning ? "WARN" : "INFO", log_search) ||
            contains_text(item.time, log_search))
            events.push_back(i);
    }
}

void Dashboard::sort_table(Field field) {
    issues.descending = field == issues.sort ? !issues.descending : field == Field::uses;
    issues.sort = field;
    issues.refresh();
}
void Dashboard::sort_causes(bool counts) {
    reverse = counts == by_count ? !reverse : !counts;
    by_count = counts;
    auto selected = causes[cause].first;
    std::ranges::sort(causes, [&](const auto& a, const auto& b) {
        auto order = by_count ? a.second <=> b.second : a.first <=> b.first;
        return reverse ? order < 0 : order > 0;
    });
    cause =
        std::ranges::find(causes, selected, &std::pair<std::string, int>::first) - causes.begin();
}

void Dashboard::focus_content() {
    pane = browsing || page == 0 || page == 2 ? Pane::table : Pane::logs;
}

void Dashboard::navigate(Event e) {
    bool sub = page == 1 || page == 2;
    bool table = page == 0 || page == 2;
    bool sidebar = pane == Pane::views || pane == Pane::sub || pane == Pane::filters;
    if (e == Event::ArrowLeft) {
        if (!sidebar)
            pane = browsing ? Pane::filters : sub ? Pane::sub : Pane::views;
        return;
    }
    if (e == Event::ArrowRight) {
        if (sidebar)
            focus_content();
        return;
    }
    std::array<Pane, 5> order{Pane::views};
    int n = 1;
    if (sub)
        order[n++] = Pane::sub;
    if (browsing)
        order[n++] = Pane::filters;
    int split = n;
    if (table)
        order[n++] = Pane::table;
    if (!browsing)
        order[n++] = Pane::logs;
    else if (issues.inspecting)
        order[n++] = Pane::inspector;
    int i = std::ranges::find(order, pane) - order.begin();
    if (e == Event::Tab || e == Event::TabReverse)
        i = (i + (e == Event::Tab ? 1 : n - 1)) % n;
    else
        i = std::clamp(i + (e == Event::ArrowUpCtrl ? -1 : 1), sidebar ? 0 : split,
                       sidebar ? split - 1 : n - 1);
    pane = order[i];
}

void Dashboard::select_row(int step) {
    auto move = [&](int& index, int count) {
        index = std::clamp(index + step, 0, std::max(0, count - 1));
    };
    switch (pane) {
    case Pane::views: {
        int next = std::clamp(page + step, 0, 4);
        if (page != next)
            show(next);
        break;
    }
    case Pane::sub:
        if (page == 1) {
            move(component, 5);
            filter_events();
        } else if ((step > 0) != browsing) {
            show(2, step > 0);
            pane = Pane::sub;
        }
        break;
    case Pane::filters:
        move(rule, issues.rules.size());
        break;
    case Pane::logs:
        move(log_row, events.size());
        break;
    case Pane::table:
        if (!browsing) {
            if (page == 0)
                move(stage, 4);
            else
                move(cause, causes.size());
            break;
        }
        [[fallthrough]];
    case Pane::inspector:
        issues.move(step, layout.capacity(issues.inspecting));
        break;
    }
}

void Dashboard::edit_rule(bool add) {
    pane = Pane::filters;
    adding = add;
    set_field(adding ? Rule{} : issues.rules[rule]);
    control = 0;
    mode = Mode::rule;
}

void Dashboard::activate() {
    if (pane == Pane::logs) {
        handle(Event::Character("/"));
        return;
    }
    if (pane == Pane::filters) {
        edit_rule(issues.rules.empty());
    } else if (pane == Pane::sub) {
        focus_content();
    } else if (pane == Pane::views) {
        if (browsing)
            show(page);
        else if (page == 1)
            pane = Pane::sub;
        else if (page == 2)
            show(2, true);
        else
            focus_content();
    } else if (browsing) {
        if (issues.count())
            issues.inspecting = !issues.inspecting;
        pane = Pane::table;
    } else if (page == 0)
        show(stage + 1);
    else {
        // Preview the cause change without throwing away the user's other filters.
        show(2, true);
        auto it = std::ranges::find(issues.rules, Field::cause, &Rule::field);
        if (it != issues.rules.end())
            rule = int(it - issues.rules.begin());
        edit_rule(it == issues.rules.end());
        set_field({Field::cause, 0, {causes[cause].first}});
        control = 2;
        choice = std::ranges::find(options, causes[cause].first) - options.begin();
    }
}

bool Dashboard::handle(Event e) {
    if (!layout.fits())
        return false;
    if (e.is_mouse())
        return mouse(e);
    if (mode != Mode::browse)
        return editor(e);
    auto& x = issues;
    if (e == Event::Character("?"))
        mode = Mode::help;
    else if (e == Event::Character("/")) {
        pane = browsing ? Pane::table : Pane::logs;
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
    else if (e == Event::Tab || e == Event::TabReverse || e == Event::ArrowLeft ||
             e == Event::ArrowRight || e == Event::ArrowUpCtrl || e == Event::ArrowDownCtrl)
        navigate(e);
    else if (e == Event::ArrowUp || e == Event::ArrowDown)
        select_row(e == Event::ArrowDown ? 1 : -1);
    else if (e == Event::Home || e == Event::End)
        select_row((e == Event::Home ? -1 : 1) *
                   std::max({5, x.count(), int(x.rules.size()), int(events.size())}));
    else if (e == Event::PageUp || e == Event::PageDown)
        select_row((e == Event::PageUp ? -1 : 1) *
                   (pane == Pane::logs ? log_capacity : layout.capacity(x.inspecting)));
    else if (e == Event::Return)
        activate();
    else if (e == Event::Escape) {
        if (browsing && x.inspecting) {
            x.inspecting = false;
            pane = Pane::table;
        } else if (browsing)
            show(2);
        else
            pane = Pane::views;
    } else if (e == Event::Character("s") || e == Event::Character("S")) {
        bool cycle = e == Event::Character("s");
        if (browsing)
            sort_table(cycle ? Field((int(x.sort) + 1) % 5) : x.sort);
        else if (page == 2)
            sort_causes(cycle ? !by_count : by_count);
    } else if (!browsing) {
        if (e == Event::Character("c")) {
            log_search.clear();
            filter_events();
        }
    } else if (e == Event::Character("f"))
        pane = Pane::filters;
    else if (e == Event::Character("e") && x.count())
        mode = Mode::export_view;
    else if (e == Event::Character("c")) {
        x.rules.clear();
        x.any = false;
        x.search.clear();
        rule = 0;
        x.refresh();
    } else if (e == Event::Character("m")) {
        x.any = !x.any;
        x.refresh();
        if (pane == Pane::inspector && !x.inspecting)
            pane = Pane::table;
    } else if (e == Event::Character("+") || e == Event::Character("a")) {
        edit_rule(true);
    } else if (pane == Pane::filters && e == Event::Delete && !x.rules.empty()) {
        x.rules.erase(x.rules.begin() + rule);
        rule = std::max(0, std::min(rule, int(x.rules.size()) - 1));
        x.refresh();
    } else if (e == Event::Character("d") && x.count()) {
        pane = Pane::table;
        activate();
    }
    return true;
}

bool Dashboard::mouse(Event e) {
    const auto m = e.mouse();
    if (m.motion != Mouse::Pressed)
        return true;
    int wheel = (m.button == Mouse::WheelDown) - (m.button == Mouse::WheelUp);
    if (!wheel && m.button != Mouse::Left)
        return true;
    auto over = [&](const Box& box) { return box.x_max > 0 && box.Contain(m.x, m.y); };
    // Clicking away from an inline search cancels its draft. Modal dialogs
    // instead consume outside clicks so underlying controls never fire.
    if (mode == Mode::search) {
        if (over(hit.search) && !wheel) {
            input->OnEvent(e);
            return true;
        }
        if (!wheel) {
            for (int i = hit.background; i < int(hit.shortcuts.size()); ++i)
                if (over(hit.shortcuts[i].first))
                    return editor(hit.shortcuts[i].second);
        }
        editor(Event::Escape);
        hit.background = 0;
    }
    // Modal controls take precedence over any links underneath them.
    if (!wheel) {
        for (int i = hit.background; i < int(hit.shortcuts.size()); ++i) {
            auto& [box, key] = hit.shortcuts[i];
            if (over(box)) {
                if (mode == Mode::browse) {
                    if (over(hit.filters))
                        pane = Pane::filters;
                    if (over(hit.table))
                        pane = Pane::table;
                }
                return handle(key);
            }
        }
    }
    if (mode == Mode::rule || mode == Mode::export_view || mode == Mode::help) {
        if (!over(hit.dialog)) {
            if (!wheel)
                editor(Event::Escape);
            return true;
        }
        if (mode == Mode::export_view && !wheel) {
            if (over(hit.csv))
                json = false;
            if (over(hit.json))
                json = true;
        }
        if (mode != Mode::rule)
            return true;
        for (int i = 0; i < 2; i++)
            if (over(hit.selectors[i])) {
                control = i;
                return editor((wheel < 0 || over(hit.previous[i])) ? Event::ArrowLeft
                                                                   : Event::ArrowRight);
            }
        if (over(hit.value)) {
            control = 2;
            if (!draft.categorical())
                input->OnEvent(e);
            else if (wheel)
                choice = std::clamp(choice + wheel, 0, int(options.size()) - 1);
            else
                for (int i = 0; i < int(hit.choices.size()) && i < int(options.size()); i++)
                    if (over(hit.choices[i])) {
                        choice = i;
                        return editor(Event::Character(" "));
                    }
        }
        return true;
    }
    if (over(hit.views)) {
        pane = Pane::views;
        if (wheel)
            select_row(wheel);
        else
            for (int i = 0; i < 5; i++)
                if (over(hit.pages[i]))
                    show(i);
    } else if (over(hit.sub)) {
        pane = Pane::sub;
        if (wheel)
            select_row(wheel);
        else
            for (int i = 0; i < 5; i++)
                if (over(hit.components[i])) {
                    if (page == 1) {
                        component = i;
                        filter_events();
                    } else
                        show(2, i == 1);
                }
    } else if (over(hit.filters)) {
        pane = Pane::filters;
        if (wheel)
            select_row(wheel);
        else
            for (auto& [box, index] : hit.rules)
                if (over(box) && index < int(issues.rules.size())) {
                    rule = index;
                    activate();
                    break;
                }
    } else if (over(hit.logs)) {
        pane = Pane::logs;
        if (wheel) {
            log_top =
                std::clamp(log_top + wheel, 0, std::max(0, int(events.size()) - log_capacity));
            select_row(wheel);
        } else if (over(hit.search))
            return handle(Event::Character("/"));
        else if (over(hit.log_rows))
            log_row = log_top + m.y - hit.log_rows.y_min;
    } else if (over(hit.inspector)) {
        pane = Pane::inspector;
        if (wheel)
            issues.scroll(wheel * 3, layout.capacity(true));
    } else if (over(hit.table)) {
        pane = Pane::table;
        if (wheel && browsing)
            issues.scroll(wheel * 3, layout.capacity(issues.inspecting));
        else if (wheel)
            select_row(wheel);
        else if (over(hit.search))
            return handle(Event::Character("/"));
        else if (over(hit.rows)) {
            int capacity = layout.capacity(issues.inspecting);
            int pos = issues.first(capacity) + m.y - hit.rows.y_min;
            if (pos < issues.count()) {
                issues.move(pos - issues.selected, capacity);
                issues.inspecting = true;
            }
        } else if (over(hit.summary_rows)) {
            int index = m.y - hit.summary_rows.y_min;
            if (page == 0)
                stage = index;
            else
                cause = index;
        } else if (over(hit.name) || over(hit.count))
            sort_causes(over(hit.count));
        else
            for (int i = 0; i < 5; i++)
                if (over(hit.columns[i]))
                    sort_table(Field(i));
    }
    return true;
}
} // namespace dashboard
