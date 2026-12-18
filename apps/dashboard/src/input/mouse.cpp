#include <algorithm>
#include <dashboard/dashboard.hpp>
namespace dashboard {
using namespace ftxui;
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
    if (state.mode == Mode::search) {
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
                if (state.mode == Mode::browse) {
                    if (over(hit.filters))
                        state.pane = Pane::filters;
                    if (over(hit.table))
                        state.pane = Pane::table;
                }
                return handle(key);
            }
        }
    }
    if (state.mode == Mode::rule || state.mode == Mode::export_view || state.mode == Mode::help) {
        if (!over(hit.dialog)) {
            if (!wheel)
                editor(Event::Escape);
            return true;
        }
        if (state.mode == Mode::export_view && !wheel) {
            if (over(hit.csv))
                state.json = false;
            if (over(hit.json))
                state.json = true;
        }
        if (state.mode != Mode::rule)
            return true;
        for (int i = 0; i < 2; i++)
            if (over(hit.selectors[i])) {
                state.editor.control = i;
                return editor((wheel < 0 || over(hit.previous[i])) ? Event::ArrowLeft
                                                                   : Event::ArrowRight);
            }
        if (over(hit.value)) {
            state.editor.control = 2;
            if (!state.editor.draft.categorical())
                input->OnEvent(e);
            else if (wheel && !state.editor.options.empty())
                state.editor.choice = std::clamp(state.editor.choice + wheel, 0,
                                                 int(state.editor.options.size()) - 1);
            else
                for (int i = 0; i < int(hit.choices.size()) && i < int(state.editor.options.size());
                     i++)
                    if (over(hit.choices[i])) {
                        state.editor.choice = i;
                        return editor(Event::Character(" "));
                    }
        }
        return true;
    }
    if (over(hit.views)) {
        state.pane = Pane::views;
        if (wheel)
            select_row(wheel);
        else
            for (int i = 0; i < int(pages.size()); i++)
                if (over(hit.pages[i]))
                    state.show(pages[i]);
    } else if (over(hit.sub)) {
        state.pane = Pane::sub;
        if (wheel)
            select_row(wheel);
        else
            for (int i = 0; i < int(hit.components.size()); i++)
                if (over(hit.components[i])) {
                    if (state.page == Page::assets) {
                        state.component = i;
                        state.filter_events();
                    } else
                        state.show(Page::shaders, i == 1);
                }
    } else if (over(hit.filters)) {
        state.pane = Pane::filters;
        if (wheel)
            select_row(wheel);
        else
            for (auto& [box, index] : hit.rules)
                if (over(box) && index < int(state.issues.rules.size())) {
                    state.rule = index;
                    activate();
                    break;
                }
    } else if (over(hit.logs)) {
        state.pane = Pane::logs;
        if (wheel) {
            state.log.scroll(wheel, state.events.size(), hit.log_capacity);
        } else if (over(hit.search))
            return handle(Event::Character("/"));
        else if (over(hit.log_rows))
            state.log.selected =
                state.log.first(state.events.size(), hit.log_capacity) + m.y - hit.log_rows.y_min;
    } else if (over(hit.inspector)) {
        state.pane = Pane::inspector;
        if (wheel)
            state.issues.cursor.scroll(wheel * 3, state.issues.count(), layout.capacity(true));
    } else if (over(hit.table)) {
        state.pane = Pane::table;
        if (wheel && state.browsing)
            state.issues.cursor.scroll(wheel * 3, state.issues.count(),
                                       layout.capacity(state.issues.inspecting));
        else if (wheel)
            select_row(wheel);
        else if (over(hit.search))
            return handle(Event::Character("/"));
        else if (over(hit.rows)) {
            int capacity = layout.capacity(state.issues.inspecting);
            int pos =
                state.issues.cursor.first(state.issues.count(), capacity) + m.y - hit.rows.y_min;
            if (pos < state.issues.count()) {
                state.issues.cursor.move(pos - state.issues.cursor.selected, state.issues.count(),
                                         capacity);
                state.issues.inspecting = true;
            }
        } else if (over(hit.summary_rows)) {
            int index = m.y - hit.summary_rows.y_min;
            if (state.page == Page::overview)
                state.stage = index;
            else
                state.cause = index;
        } else if (over(hit.name) || over(hit.count))
            state.sort_causes(over(hit.count));
        else
            for (int i = 0; i < field_count; i++)
                if (over(hit.columns[i]))
                    state.sort_table(Field(i));
    }
    return true;
}
} // namespace dashboard
