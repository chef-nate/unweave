#include <algorithm>
#include <dashboard/dashboard.hpp>
namespace dashboard {
using namespace ftxui;
void Dashboard::navigate(Event e) {
    bool sub = state.page == Page::assets || state.page == Page::shaders;
    bool table = state.page == Page::overview || state.page == Page::shaders;
    bool sidebar =
        state.pane == Pane::views || state.pane == Pane::sub || state.pane == Pane::filters;
    if (e == Event::ArrowLeft) {
        if (!sidebar)
            state.pane = state.browsing ? Pane::filters : sub ? Pane::sub : Pane::views;
        return;
    }
    if (e == Event::ArrowRight) {
        if (sidebar)
            state.focus_content();
        return;
    }
    std::array<Pane, 5> order{Pane::views};
    int n = 1;
    if (sub)
        order[n++] = Pane::sub;
    if (state.browsing)
        order[n++] = Pane::filters;
    int split = n;
    if (table)
        order[n++] = Pane::table;
    if (!state.browsing)
        order[n++] = Pane::logs;
    else if (state.issues.inspecting)
        order[n++] = Pane::inspector;
    int i = std::ranges::find(order, state.pane) - order.begin();
    if (e == Event::Tab || e == Event::TabReverse)
        i = (i + (e == Event::Tab ? 1 : n - 1)) % n;
    else
        i = std::clamp(i + (e == Event::ArrowUpCtrl ? -1 : 1), sidebar ? 0 : split,
                       sidebar ? split - 1 : n - 1);
    state.pane = order[i];
}

void Dashboard::select_row(int step) {
    auto move = [&](int& index, int count) {
        index = std::clamp(index + step, 0, std::max(0, count - 1));
    };
    switch (state.pane) {
    case Pane::views: {
        int next = std::clamp(int(state.page) + step, 0, int(pages.size()) - 1);
        if (int(state.page) != next)
            state.show(pages[next]);
        break;
    }
    case Pane::sub:
        if (state.page == Page::assets) {
            move(state.component, state.report[state.page].phases.size() + 1);
            state.filter_events();
        } else if ((step > 0) != state.browsing) {
            state.show(Page::shaders, step > 0);
            state.pane = Pane::sub;
        }
        break;
    case Pane::filters:
        move(state.rule, state.issues.rules.size());
        break;
    case Pane::logs:
        state.log.move(step, state.events.size(), hit.log_capacity);
        break;
    case Pane::table:
        if (!state.browsing) {
            if (state.page == Page::overview)
                move(state.stage, pages.size() - 1);
            else
                move(state.cause, state.causes.size());
            break;
        }
        [[fallthrough]];
    case Pane::inspector:
        state.issues.cursor.move(step, state.issues.count(),
                                 layout.capacity(state.issues.inspecting));
        break;
    }
}

void Dashboard::activate() {
    if (state.pane == Pane::logs) {
        handle(Event::Character("/"));
        return;
    }
    if (state.pane == Pane::filters) {
        edit_rule(state.issues.rules.empty());
    } else if (state.pane == Pane::sub) {
        state.focus_content();
    } else if (state.pane == Pane::views) {
        if (state.browsing)
            state.show(state.page);
        else if (state.page == Page::assets)
            state.pane = Pane::sub;
        else if (state.page == Page::shaders)
            state.show(Page::shaders, true);
        else
            state.focus_content();
    } else if (state.browsing) {
        if (state.issues.count())
            state.issues.inspecting = !state.issues.inspecting;
        state.pane = Pane::table;
    } else if (state.page == Page::overview)
        state.show(pages[state.stage + 1]);
    else if (!state.causes.empty()) {
        // Preview the cause change without throwing away the user's other filters.
        state.show(Page::shaders, true);
        auto it = std::ranges::find(state.issues.rules, Field::cause, &Rule::field);
        if (it != state.issues.rules.end())
            state.rule = int(it - state.issues.rules.begin());
        edit_rule(it == state.issues.rules.end());
        set_field({Field::cause, 0, {state.causes[state.cause].first}});
        state.editor.control = 2;
        state.editor.choice =
            std::ranges::find(state.editor.options, state.causes[state.cause].first) -
            state.editor.options.begin();
    }
}

} // namespace dashboard
