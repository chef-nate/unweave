#include <algorithm>
#include <chrono>
#include <dashboard/dashboard.hpp>
#include <format>
#include <fstream>
namespace dashboard {
using namespace ftxui;
bool Dashboard::handle(Event e) {
    if (!layout.fits())
        return false;
    if (e.is_mouse())
        return mouse(e);
    state.hovered.reset();
    if (state.mode != Mode::browse)
        return editor(e);
    if (e == Event::Character("x"))
        state.cancel = state.running();
    if (!state.running()) {
        if (e == Event::Character("r")) {
            if (state.request.discovery())
                state.discover = true;
            else
                state.start = true;
            return true;
        }
        if (e == Event::Character("M") || (e == Event::Character("m") && !state.browsing)) {
            if (state.maps.empty())
                state.discover = true;
            else
                open_picker();
            return true;
        }
        if (state.page_count && (e == Event::Character("[") || e == Event::Character("]"))) {
            state.switch_item = e == Event::Character("[") ? -1 : 1;
            return true;
        }
    }
    auto& x = state.issues;
    if (e == Event::Character("?"))
        state.mode = Mode::help;
    else if (e == Event::Character("/")) {
        state.pane = state.browsing ? Pane::table : Pane::logs;
        state.mode = Mode::search;
        state.query = state.browsing ? x.search : state.log_search;
        edit(state.query);
    } else if (e == Event::Character("i") && !state.running() && (!state.page_count || state.item))
        state.show(x.extraction && state.page != Page::shaders ? Page::assets : Page::shaders,
                   true);
    else if (e == Event::Character("e") && state.browsing && (x.extraction || x.shaders)) {
        auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
        auto path = std::format("unweave-{}.csv", stamp);
        std::ofstream file(path, std::ios::binary | std::ios::noreplace);
        if (file)
            x.write_csv(file);
        file.close();
        x.export_status = file ? "Saved " + path : "Could not write " + path;
    } else if (e == Event::Character("v"))
        state.pane = Pane::views;
    else if (e.is_character() && e.character().size() == 1 && e.character()[0] >= '1' &&
             e.character()[0] < '1' + int(pages.size()))
        state.show(pages[e.character()[0] - '1']);
    else if (e == Event::Tab || e == Event::TabReverse || e == Event::ArrowLeft ||
             e == Event::ArrowRight || e == Event::ArrowUpCtrl || e == Event::ArrowDownCtrl)
        navigate(e);
    else if (e == Event::ArrowUp || e == Event::ArrowDown)
        select_row(e == Event::ArrowDown ? 1 : -1);
    else if (e == Event::Home || e == Event::End)
        select_row((e == Event::Home ? -1 : 1) *
                   std::max({int(pages.size()), int(state.causes.size()),
                             int(state.report[state.page].counts.size()),
                             int(state.report[Page::assets].phases.size()), x.count(),
                             int(x.rules.size()), int(state.events.size())}));
    else if (e == Event::PageUp || e == Event::PageDown)
        select_row((e == Event::PageUp ? -1 : 1) *
                   (state.pane == Pane::logs ? hit.log_capacity : layout.capacity(x.inspecting)));
    else if (e == Event::Return)
        activate();
    else if (e == Event::Escape) {
        if (state.browsing && x.inspecting) {
            x.inspecting = false;
            state.pane = Pane::table;
        } else if (state.browsing)
            state.show(state.page);
        else
            state.pane = Pane::views;
    } else if (e == Event::Character("s") || e == Event::Character("S")) {
        bool cycle = e == Event::Character("s");
        if (state.browsing)
            state.sort_table(cycle ? Field((int(x.sort) + 1) % field_count) : x.sort);
        else if (state.page == Page::shaders)
            state.sort_causes(cycle ? !state.by_count : state.by_count);
    } else if (!state.browsing) {
        if (e == Event::Character("c")) {
            state.log_search.clear();
            state.filter_events();
        }
    } else if (e == Event::Character("f"))
        state.pane = Pane::filters;
    else if (e == Event::Character("c")) {
        x.rules.clear();
        x.any = false;
        x.search.clear();
        state.rule = 0;
        x.refresh();
    } else if (e == Event::Character("m")) {
        x.any = !x.any;
        x.refresh();
        if (state.pane == Pane::inspector && !x.inspecting)
            state.pane = Pane::table;
    } else if (e == Event::Character("+") || e == Event::Character("a")) {
        edit_rule(true);
    } else if (state.pane == Pane::filters && e == Event::Delete && !x.rules.empty()) {
        x.rules.erase(x.rules.begin() + state.rule);
        state.rule = std::max(0, std::min(state.rule, int(x.rules.size()) - 1));
        x.refresh();
    } else if (e == Event::Character("d") && x.count()) {
        state.pane = Pane::table;
        activate();
    }
    return true;
}

} // namespace dashboard
