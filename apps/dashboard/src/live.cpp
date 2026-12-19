#include <algorithm>
#include <dashboard/live.hpp>
#include <dashboard/widgets/report.hpp>
#include <map>
namespace dashboard {
Explorer results(const unweave::Run& run) {
    Explorer x;
    x.extraction = true;
    std::unordered_map<std::string_view, size_t> uses;
    auto count = [&](const unweave::asset::ObjectLink& ref, size_t n = 1) {
        if (ref.target)
            uses[ref.target->path] += n;
    };
    for (auto& l : run.scene.levels)
        for (auto& m : l.meshes) {
            count(m.mesh, m.placement_count());
            for (auto& link : m.overrides)
                count(link);
        }
    for (auto& [_, m] : run.geometry)
        if (m)
            for (auto& slot : m->materials)
                count(slot.material);
    for (auto& [_, m] : run.materials)
        if (m) {
            count(m->parent);
            for (auto& p : m->parameters)
                count(p.texture);
            if (m->references)
                for (auto& ref : *m->references)
                    count(ref);
        }
    auto asset = [&](const auto& id, std::string category, std::string detail, std::string status) {
        auto name = id.path.substr(id.path.find_last_of(".:") + 1);
        x.records.push_back({name, category, status, detail, uses[id.path], id.path, id.container,
                             detail, "", id.class_name, ""});
    };
    for (auto& l : run.scene.levels)
        asset(l.world, "Level",
              std::format("{} actors, {} components, {} builds", l.actors.size(),
                          l.components.size(), l.builds.size()),
              l.issues.empty() ? "Read" : "Partial");
    for (auto& [_, m] : run.geometry)
        if (m) {
            auto available =
                std::ranges::count_if(m->lods, [](auto& lod) { return lod.available(); });
            bool partial =
                !m->issues.empty() || size_t(available) != m->lods.size() ||
                std::ranges::any_of(m->lods, [](auto& lod) { return !lod.issues.empty(); });
            asset(m->identity, "Mesh",
                  std::format("{} / {} LODs, {} slots, {} shapes", available, m->lods.size(),
                              m->materials.size(), m->collision ? m->collision->shapes.size() : 0),
                  partial ? "Partial" : "Read");
        }
    for (auto& [_, m] : run.materials)
        if (m)
            asset(m->identity, "Material",
                  std::format("{} parameters, {} resources",
                              m->parameters.size() + m->defaults.size(), m->resources.size()),
                  m->issues.empty() ? "Read" : "Partial");
    auto texture = [&](const auto& t) {
        asset(t.identity, "Texture",
              std::format("{} {} x {}, {} mips", t.format, t.width, t.height, t.mips.size()),
              t.virtual_texture || t.mips.empty() ? "Unavailable" : "Read");
    };
    for (auto& [_, t] : run.textures)
        if (t)
            texture(*t);
    if (run.texture)
        texture(*run.texture);
    if (run.shaders)
        for (auto& a : run.shaders->archives)
            x.records.push_back({a.path.substr(a.path.rfind('/') + 1), "Archive", "Read",
                                 std::format("{} maps, {} groups", a.maps.size(), a.groups.size()),
                                 0, a.path, a.container,
                                 std::format("{} output rows", a.shaders.size()), "", "Shader data",
                                 ""});
    for (auto& d : run.diagnostics) {
        auto phase = unweave::phase_names[int(d.phase)];
        auto cause =
            d.cause.empty() ? std::string(phase) + (d.error ? " failure" : " warning") : d.cause;
        x.records.push_back({d.error ? "Error" : "Warning", phase, cause, d.message, 1, d.message,
                             "", cause, "", phase, ""});
    }
    if (run.error)
        x.records.push_back({"Error", run.progress.phase_name(), "Run failure", run.error->message,
                             1, run.error->message});
    std::ranges::sort(x.records, {}, &Issue::detail);
    x.refresh();
    return x;
}
Report report(const unweave::Progress& p, const std::string& map, const unweave::Run* run) {
    Report r;
    r.scope = map.empty() ? "Discovery" : map.substr(map.rfind('/') + 1);
    if (auto dot = r.scope.find('.'); dot != std::string::npos)
        r.scope.resize(dot);
    r.activity = p.phase_name();
    r.workers = p.workers;
    r.levels = p.levels;
    r.actors = p.actors;
    r.instances = p.instances;
    r.warnings = p.warnings;
    r.errors = p.meshes.failed + p.failed_assets;
    auto& a = r.stages[int(Page::assets)];
    constexpr std::array states{Result::running, Result::complete, Result::partial,
                                Result::cancelled, Result::failed};
    a.result = states[int(p.status)];
    a.elapsed = p.elapsed;
    a.phases = {{"Open", p.opening, ""}};
    if (p.phase == unweave::Phase::texture || p.phase == unweave::Phase::decode) {
        a.phases.push_back({"Texture", p.texture_read, ""});
        if (p.phase == unweave::Phase::decode)
            a.phases.push_back({"Decode", p.decoding, ""});
        if (run && run->texture) {
            auto& t = *run->texture;
            a.counts = {{"Format", t.format},
                        {"Dimensions", std::format("{} x {}", t.width, t.height)},
                        {"Mips / slices", std::format("{} / {}", t.mips.size(), t.slices)},
                        {"Selected mip", t.ordinal ? std::to_string(*t.ordinal) : "N/A"},
                        {"Payload / decoded bytes",
                         std::format("{} / {}", t.payload.size(),
                                     run->image ? run->image->pixels.size() : 0)}};
        }
    } else if (map.empty()) {
        a.phases.push_back({"Discover", p.discovery, ""});
        a.counts = {{"Containers", style::grouped(p.containers)},
                    {"Packages", style::grouped(p.packages)},
                    {"Maps", style::grouped(p.maps)}};
    } else {
        a.phases.push_back({"Levels", p.traversal, ""});
        a.phases.push_back({"Meshes", p.geometry, ""});
        a.phases.push_back({"Materials", p.material_read, ""});
        a.phases.push_back({"Textures", p.texture_metadata, ""});
        a.phases.push_back({"Shader data", p.shader_read, "Shaders"});
        auto& m = p.meshes;
        a.counts = {{"Levels / placements", std::format("{} / {}", p.levels, p.placements)},
                    {"Meshes done / partial / total",
                     std::format("{} / {} / {}", m.complete, m.partial, m.requested)},
                    {"Materials / textures", std::format("{} / {}", p.materials, p.textures)},
                    {"Registries / linked LODs", std::format("{} / {}", p.registries, p.lit_lods)},
                    {"Matched resources / total",
                     std::format("{} / {}", p.matched_resources, p.resources)}};
        a.phases[1].counts = {
            {"Levels / actors / components",
             std::format("{} / {} / {}", p.levels, p.actors, p.components)},
            {"Environment / registries", std::format("{} / {}", p.environment, p.registries)},
            {"Builds / linked LODs", std::format("{} / {}", p.builds, p.lit_lods)},
            {"Placements / instances", std::format("{} / {}", p.placements, p.instances)},
            {"Unassigned components", style::grouped(p.unassigned)}};
        a.phases[2].counts = {
            {"LODs / sections / triangles",
             std::format("{} / {} / {}", m.lods, m.sections, m.triangles)},
            {"Bodies / primitives / hulls",
             std::format("{} / {} / {}", m.bodies, m.boxes + m.spheres + m.capsules, m.convex)},
            {"Opaque physics entries", style::grouped(m.opaque)},
            {"Managed allocations (MiB)", style::grouped(m.allocated_bytes >> 20)},
            {"Meshes / second", p.geometry > 0
                                    ? std::format("{:.0f}", (m.complete + m.partial) / p.geometry)
                                    : "N/A"}};
        a.phases[3].counts = {{"Materials", style::grouped(p.materials)},
                              {"Parameters", style::grouped(p.parameters)},
                              {"Resource slots", style::grouped(p.resources)}};
        a.phases[4].counts = {{"Textures", style::grouped(p.textures)},
                              {"Mip records", style::grouped(p.mips)}};
        a.phases[5].counts = {
            {"Archives / groups / PSOs", std::format("{} / {} / {}", p.archives, p.groups, p.psos)},
            {"Map rows / output rows", std::format("{} / {}", p.shader_maps, p.outputs)},
            {"Matched resources", style::grouped(p.matched_resources)}};
    }
    a.diagnostic_summary = std::format("{} warnings", p.warnings);
    auto time = style::seconds(p.elapsed);
    if (!map.empty() && p.meshes.requested)
        a.events.push_back({time,
                            std::format("{} vertices across {} available LODs",
                                        style::grouped(p.meshes.vertices), p.meshes.lods),
                            false, 3});
    auto component = [](unweave::Phase phase) {
        using enum unweave::Phase;
        switch (phase) {
        case open:
            return 1;
        case meshes:
        case decode:
            return 3;
        case materials:
            return 4;
        case textures:
            return 5;
        case shaders:
            return 6;
        default:
            return 2;
        }
    };
    if (run) {
        if (run->error) {
            ++r.errors;
            a.events.push_back(
                {time, r.activity + ": " + run->error->message, true, component(p.phase), true});
        }
        std::map<std::pair<int, std::string>, size_t> totals;
        for (auto& issue : run->diagnostics)
            ++totals[{component(issue.phase),
                      issue.cause.empty() ? std::string(unweave::phase_names[int(issue.phase)]) +
                                                (issue.error ? " failure" : " warning")
                                          : issue.cause}];
        for (auto& [key, count] : totals)
            if (count > 1)
                a.events.push_back(
                    {time, std::format("{} × {}", count, key.second), true, key.first});
        for (auto& issue : run->diagnostics)
            a.events.push_back({time, issue.message, true, component(issue.phase), issue.error});
    }
    a.events.push_back(
        {time, r.activity + " · " + style::result_text(a.result), false, component(p.phase)});
    auto& overview = r.stages[int(Page::overview)];
    overview.result = a.result;
    overview.elapsed = p.elapsed;
    overview.diagnostic_summary = a.diagnostic_summary;
    overview.events = a.events;
    overview.counts = a.counts;
    return r;
}
} // namespace dashboard
