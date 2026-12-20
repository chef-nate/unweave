#include <algorithm>
#include <charconv>
#include <dashboard/dashboard.hpp>

namespace dashboard {
using namespace ftxui;
std::expected<unweave::Request, std::string> State::selection() const {
    const auto& p = picker;
    unweave::Request r{.inputs = request.inputs, .workers = p.workers};
    if (p.map())
        r.until = p.endpoint;
    switch (p.workload) {
    case Workload::map:
        if (matches.empty())
            return std::unexpected("Select a matching map");
        r.world = unweave::world_path(maps.at(matches.at(choice)));
        break;
    case Workload::all:
        r.all_maps = true;
        break;
    case Workload::audit:
        r.audit = true;
        break;
    case Workload::member:
        if (p.hash.empty())
            return std::unexpected("Enter a 40-digit SM6 shader hash");
        r.member = p.hash;
        break;
    case Workload::texture:
        if (p.texture.empty())
            return std::unexpected("Enter a texture export path");
        r.texture = p.texture;
        if (!p.mip.empty()) {
            auto end = p.mip.data() + p.mip.size();
            auto result = std::from_chars(p.mip.data(), end, r.mip.emplace());
            if (result.ec != std::errc{} || result.ptr != end)
                return std::unexpected("Invalid mip ordinal");
        }
        break;
    }
    auto plan = unweave::resolve(r);
    if (!plan)
        return std::unexpected(plan.error());
    r.retain = request.retain && plan->scope != unweave::ShaderScope::none;
    return r;
}

void Dashboard::focus_setting(Setting field) {
    auto& p = state.picker;
    p.focus = field;
    if (field == Setting::search)
        edit(p.workload == Workload::texture  ? p.texture
             : p.workload == Workload::member ? p.hash
                                              : state.query);
    if (field == Setting::mip)
        edit(p.mip);
}

void Dashboard::open_picker() {
    if (state.running())
        return;
    state.mode = Mode::maps;
    state.query.clear();
    state.match_maps();
    auto& r = state.request;
    auto& p = state.picker;
    p.error.clear();
    if (r.discovery() || !r.world.empty() || r.all_maps)
        p.endpoint = r.until;
    p.workers = r.workers;
    p.workload = r.audit              ? Workload::audit
                 : r.all_maps         ? Workload::all
                 : !r.member.empty()  ? Workload::member
                 : !r.texture.empty() ? Workload::texture
                                      : Workload::map;
    if (!r.member.empty())
        p.hash = r.member;
    if (!r.texture.empty()) {
        p.texture = r.texture;
        p.mip = r.mip ? std::to_string(*r.mip) : "";
    }
    if (!r.world.empty())
        for (int i = 0; i < int(state.matches.size()); ++i)
            if (unweave::world_path(state.maps[state.matches[i]]) == r.world)
                state.choice = i;
    focus_setting(p.text() ? Setting::search : Setting::workload);
}

bool Dashboard::picker_event(Event e) {
    auto& p = state.picker;
    if (e == Event::Return) {
        auto request = state.selection();
        if (!request)
            p.error = request.error();
        else {
            state.request = std::move(*request);
            state.start = true;
            state.mode = Mode::browse;
        }
        return true;
    }
    if (e == Event::Custom)
        return true;
    p.error.clear();
    auto available = [&](Setting field) {
        if (field == Setting::search)
            return p.text();
        if (field == Setting::mip)
            return p.workload == Workload::texture;
        if (field == Setting::endpoint)
            return p.map();
        return true;
    };
    if (e == Event::Tab || e == Event::TabReverse) {
        int i = int(p.focus);
        do {
            i = (i + (e == Event::Tab ? 1 : 4)) % 5;
        } while (!available(Setting(i)));
        focus_setting(Setting(i));
        return true;
    }
    if (p.focus == Setting::search && p.workload == Workload::map &&
        (e == Event::ArrowUp || e == Event::ArrowDown || e == Event::PageUp ||
         e == Event::PageDown || e == Event::Home || e == Event::End)) {
        int step = e == Event::Home        ? -int(state.maps.size())
                   : e == Event::End       ? int(state.maps.size())
                   : e == Event::PageUp    ? -8
                   : e == Event::PageDown  ? 8
                   : e == Event::ArrowDown ? 1
                                           : -1;
        state.choice =
            std::clamp(state.choice + step, 0, std::max(0, int(state.matches.size()) - 1));
        return true;
    }
    bool shortcut = e == Event::F2 || e == Event::F3 || e == Event::F4;
    if (!shortcut && p.focus >= Setting::search) {
        if (input->OnEvent(e) && p.workload == Workload::map)
            state.match_maps();
        return true;
    }
    if (!shortcut && e != Event::ArrowLeft && e != Event::ArrowRight && e != Event::ArrowDown &&
        e != Event::ArrowUp)
        return true;
    int step = e == Event::ArrowLeft || e == Event::ArrowUp ? -1 : 1;
    auto cycle = [&](int i, int n) { return (i + n + step) % n; };
    auto setting = e == Event::F2   ? Setting::workload
                   : e == Event::F3 ? Setting::endpoint
                   : e == Event::F4 ? Setting::workers
                                    : p.focus;
    if (setting == Setting::workload) {
        p.workload = Workload(cycle(int(p.workload), unweave::shader_available ? 5 : 3));
        if (shortcut)
            focus_setting(p.text() ? Setting::search : Setting::workload);
    } else if (setting == Setting::endpoint && p.map())
        p.endpoint = unweave::Endpoint(cycle(int(p.endpoint), unweave::shader_available ? 3 : 2));
    else if (setting == Setting::workers)
        p.workers = cycle(p.workers, unweave::asset::mesh_batch_size + 1);
    return true;
}
} // namespace dashboard
