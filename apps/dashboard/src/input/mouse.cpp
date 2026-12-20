#include <algorithm>
#include <dashboard/dashboard.hpp>
namespace dashboard {
using namespace ftxui;
bool Dashboard::mouse(Event e) {
    const auto m = e.mouse();
    auto over = [&](const Box& box) { return box.x_max > 0 && box.Contain(m.x, m.y); };
    auto panel_at_pointer = [&]() -> std::optional<Pane> {
        for (int i = 0; i < int(Pane::count); ++i)
            if (over(hit.panels[i]))
                return Pane(i);
        return std::nullopt;
    };
    if (m.motion == Mouse::Moved) {
        state.hovered = state.mode == Mode::browse ? panel_at_pointer() : std::nullopt;
        return true;
    }
    if (m.motion != Mouse::Pressed)
        return true;
    int wheel = (m.button == Mouse::WheelDown) - (m.button == Mouse::WheelUp);
    if (!wheel && m.button != Mouse::Left)
        return true;
    state.hovered.reset();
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
    // Panel geometry and keyboard focus share the same Pane identifier.
    auto target = state.mode == Mode::browse ? panel_at_pointer() : std::nullopt;
    if (target) {
        if (wheel && pointer_only(*target))
            return true;
        state.pane = *target;
    }
    // Modal controls take precedence over any links underneath them.
    if (!wheel) {
        for (int i = hit.background; i < int(hit.shortcuts.size()); ++i) {
            auto& [box, key] = hit.shortcuts[i];
            if (over(box)) {
                return handle(key);
            }
        }
    }
    if (state.mode == Mode::maps) {
        if (!over(hit.dialog))
            return wheel ? true : editor(Event::Escape);
        for (int n = 0; n < 3; ++n)
            if (over(hit.settings[n])) {
                focus_setting(Setting(n));
                return editor(wheel < 0 || over(hit.back[n]) ? Event::ArrowLeft
                                                             : Event::ArrowRight);
            }
        if (wheel) {
            if (state.picker.workload == Workload::map) {
                focus_setting(Setting::search);
                return editor(wheel > 0 ? Event::ArrowDown : Event::ArrowUp);
            }
            return true;
        }
        if (over(hit.picker_text) || over(hit.mip)) {
            focus_setting(over(hit.mip) ? Setting::mip : Setting::search);
            input->OnEvent(e);
        }
        for (int i = 0; i < int(hit.choices.size()); ++i)
            if (over(hit.choices[i]) && hit.first_choice + i < int(state.matches.size())) {
                state.choice = hit.first_choice + i;
                return editor(Event::Return);
            }
        return true;
    }
    if (state.mode == Mode::rule || state.mode == Mode::help) {
        if (!over(hit.dialog)) {
            if (!wheel)
                editor(Event::Escape);
            return true;
        }
        if (state.mode != Mode::rule)
            return true;
        for (int i = 0; i < int(hit.selectors.size()); i++)
            if (over(hit.selectors[i])) {
                state.editor.control = Control(i);
                return editor((wheel < 0 || over(hit.previous[i])) ? Event::ArrowLeft
                                                                   : Event::ArrowRight);
            }
        if (over(hit.value)) {
            state.editor.control = Control::value;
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
    if (!target)
        return true;
    if (wheel) {
        if (state.pane == Pane::logs)
            state.log.scroll(wheel, state.events.size(), hit.log_capacity);
        else if ((state.pane == Pane::table || state.pane == Pane::inspector) && state.browsing)
            state.issues.cursor.scroll(wheel * 3, state.issues.count(),
                                       layout.capacity(state.issues.inspecting));
        else
            select_row(wheel);
        return true;
    }
    if (state.pane == Pane::views) {
        for (int i = 0; i < int(pages.size()); i++)
            if (over(hit.pages[i]))
                state.show(pages[i]);
    } else if (state.pane == Pane::sub) {
        for (int i = 0; i < int(hit.components.size()); i++)
            if (over(hit.components[i])) {
                if (state.page == Page::assets) {
                    state.component = i;
                    state.filter_events();
                } else {
                    state.show(Page::shaders, i == 1);
                    state.pane = Pane::sub;
                }
            }
    } else if (state.pane == Pane::filters) {
        for (auto& [box, index] : hit.rules)
            if (over(box) && index < int(state.issues.rules.size())) {
                state.rule = index;
                activate();
                break;
            }
    } else if (state.pane == Pane::logs) {
        if (over(hit.search))
            return handle(Event::Character("/"));
        else if (over(hit.log_rows))
            state.log.selected =
                state.log.first(state.events.size(), hit.log_capacity) + m.y - hit.log_rows.y_min;
    } else if (state.pane == Pane::table) {
        if (over(hit.search))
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
