#include <algorithm>
#include <dashboard/dashboard.hpp>
namespace dashboard {
using namespace ftxui;
void Dashboard::edit(std::string& text) {
    InputOption style;
    style.multiline = false;
    style.cursor_position = static_cast<int>(text.size());
    style.transform = [](InputState state) { return state.element; };
    input = Input(&text, "", style);
}
void Dashboard::set_field(Rule next) {
    state.editor.draft = std::move(next);
    state.editor.choice = 0;
    if (state.editor.draft.categorical())
        state.editor.options = state.issues.choices(state.editor.draft.field);
    else
        edit(state.editor.draft.input);
}
bool Dashboard::editor(Event e) {
    if (e == Event::Escape) {
        state.mode = Mode::browse;
        return true;
    }
    if (state.mode == Mode::maps) {
        if (e == Event::Return) {
            if (!state.matches.empty()) {
                state.selected_map = state.maps[state.matches[state.choice]];
                state.start = true;
                state.mode = Mode::browse;
            }
        } else if (e == Event::ArrowDown || e == Event::ArrowUp)
            state.choice = std::clamp(state.choice + (e == Event::ArrowDown ? 1 : -1), 0,
                                      std::max(0, int(state.matches.size()) - 1));
        else if (input->OnEvent(e))
            state.match_maps();
        return true;
    }
    if (state.mode == Mode::help) {
        if (e == Event::Character("?") || e == Event::Return || e == Event::Character("q"))
            state.mode = Mode::browse;
        return true;
    }
    if (state.mode == Mode::export_view) {
        if (e == Event::ArrowLeft || e == Event::ArrowRight || e == Event::Tab ||
            e == Event::TabReverse)
            state.json = !state.json;
        return true;
    }
    if (state.mode == Mode::search) {
        if (e == Event::Return) {
            if (state.browsing) {
                state.issues.search = state.query;
                state.issues.refresh();
            } else {
                state.log_search = state.query;
                state.filter_events();
            }
            state.mode = Mode::browse;
        } else
            input->OnEvent(e);
        return true;
    }
    int delta = (e == Event::ArrowRight || e == Event::ArrowDown || e == Event::Tab) ? 1 : -1;
    if (e == Event::Return) {
        if (!state.editor.draft.valid()) {
            state.editor.control = Control::value;
            return true;
        }
        if (state.editor.adding) {
            state.rule = state.issues.rules.size();
            state.issues.rules.push_back(state.editor.draft);
        } else
            state.issues.rules[state.rule] = state.editor.draft;
        state.issues.refresh();
        state.mode = Mode::browse;
    } else if (e == Event::Tab || e == Event::TabReverse)
        state.editor.control = Control((int(state.editor.control) + delta + int(Control::count)) %
                                       int(Control::count));
    else if (e == Event::ArrowUp || e == Event::ArrowDown) {
        if (state.editor.control == Control::value && state.editor.draft.categorical() &&
            !state.editor.options.empty() && (state.editor.choice > 0 || delta > 0))
            state.editor.choice =
                std::min(state.editor.choice + delta, int(state.editor.options.size()) - 1);
        else
            state.editor.control =
                Control(std::clamp(int(state.editor.control) + delta, 0, int(Control::value)));
    } else if (state.editor.control == Control::value) {
        if (!state.editor.draft.categorical())
            input->OnEvent(e);
        else if (!state.editor.options.empty() && e == Event::Character(" ")) {
            auto& v = state.editor.options[state.editor.choice];
            if (!std::erase(state.editor.draft.values, v))
                state.editor.draft.values.push_back(v);
        }
    } else if (e == Event::ArrowLeft || e == Event::ArrowRight) {
        if (state.editor.control == Control::field)
            set_field({Field((int(state.editor.draft.field) + delta + field_count) % field_count)});
        else {
            int n = state.editor.draft.operators().size();
            state.editor.draft.op = (state.editor.draft.op + delta + n) % n;
        }
    }
    return true;
}
void Dashboard::edit_rule(bool add) {
    state.pane = Pane::filters;
    state.editor.adding = add;
    set_field(state.editor.adding ? Rule{} : state.issues.rules[state.rule]);
    state.editor.control = Control::field;
    state.mode = Mode::rule;
}

} // namespace dashboard
