#include <algorithm>
#include <dashboard/dashboard.hpp>
namespace dashboard {
using namespace ftxui;
void Dashboard::navigate(Event e) {
    std::array<Pane, int(Pane::count)> order{Pane::views};
    int n = 1;
    if (state.has_submenu())
        order[n++] = Pane::sub;
    if (state.browsing)
        order[n++] = Pane::filters;
    // Insert only the clicked informational panel at its visual position.
    if (state.pane == Pane::stats || state.pane == Pane::extra)
        order[n++] = state.pane;
    int split = n;
    if (state.pane == Pane::timing)
        order[n++] = state.pane;
    if (state.has_table())
        order[n++] = Pane::table;
    if (state.pane == Pane::extraction || state.pane == Pane::results)
        order[n++] = state.pane;
    if (!state.browsing)
        order[n++] = Pane::logs;
    else if (state.issues.inspecting)
        order[n++] = Pane::inspector;
    auto visible = std::span(order).first(n);
    int i = std::ranges::find(visible, state.pane) - visible.begin();
    bool sidebar = i < split;
    if (e == Event::ArrowLeft || e == Event::ArrowRight) {
        if (sidebar && e == Event::ArrowRight)
            state.pane = order[split];
        if (!sidebar && e == Event::ArrowLeft)
            state.pane = order[split - 1];
        return;
    }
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
    case Pane::stats:
    case Pane::extra:
    case Pane::timing:
    case Pane::extraction:
    case Pane::results:
    case Pane::count:
        break;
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
            else if (state.causes.empty()) {
                auto total = int(state.report[state.page].counts.size());
                int capacity = layout.roomy ? 13 : layout.small ? 8 : 9;
                move(state.cause, total > capacity ? total - capacity + 2 : 1);
            } else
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
    if (pointer_only(state.pane))
        return;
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
        else if (state.page == Page::assets && state.has_submenu())
            state.pane = Pane::sub;
        else if (state.page == Page::shaders && state.has_table())
            state.show(Page::shaders, true);
        else
            state.focus_content();
    } else if (state.browsing) {
        if (state.issues.count())
            state.issues.inspecting = !state.issues.inspecting;
        state.pane = Pane::table;
    } else if (state.page == Page::overview)
        state.show(pages[state.stage + 1]);
    else if (state.page == Page::shaders && state.issues.shaders)
        state.show(Page::shaders, true);
    else if (!state.causes.empty()) {
        // Preview the cause change without throwing away the user's other filters.
        state.show(Page::shaders, true);
        auto it = std::ranges::find(state.issues.rules, Field::cause, &Rule::field);
        if (it != state.issues.rules.end())
            state.rule = int(it - state.issues.rules.begin());
        edit_rule(it == state.issues.rules.end());
        set_field({Field::cause, 0, {state.causes[state.cause].first}});
        state.editor.control = Control::value;
        state.editor.choice =
            std::ranges::find(state.editor.options, state.causes[state.cause].first) -
            state.editor.options.begin();
    }
}

} // namespace dashboard
