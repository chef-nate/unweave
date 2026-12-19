#include <dashboard/live.hpp>
#include <dashboard/widgets/report.hpp>
namespace dashboard {
Report report(const unweave::Progress& p, const std::string& map, const unweave::Run* run) {
    Report r;
    r.scope = map.empty() ? "Discovery" : map.substr(map.rfind('/') + 1);
    if (auto dot = r.scope.find('.'); dot != std::string::npos)
        r.scope.resize(dot);
    r.activity = p.phase_name();
    r.workers = 1;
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
        a.counts = {
            {"Levels / actors / components",
             std::format("{} / {} / {}", p.levels, p.actors, p.components)},
            {"Environment / registries", std::format("{} / {}", p.environment, p.registries)},
            {"Bodies / primitives / hulls",
             std::format("{} / {} / {}", m.bodies, m.boxes + m.spheres + m.capsules, m.convex)},
            {"Archives / groups / PSOs", std::format("{} / {} / {}", p.archives, p.groups, p.psos)},
            {"Matched resources", style::grouped(p.matched_resources)},
            {"Builds / linked LODs", std::format("{} / {}", p.builds, p.lit_lods)},
            {"Placements / instances", std::format("{} / {}", p.placements, p.instances)},
            {"Unassigned components", style::grouped(p.unassigned)},
            {"Meshes done / partial / total",
             std::format("{} / {} / {}", m.complete, m.partial, m.requested)},
            {"LODs / sections / triangles",
             std::format("{} / {} / {}", m.lods, m.sections, m.triangles)},
            {"Materials / resources", std::format("{} / {}", p.materials, p.resources)},
            {"Textures / mips", std::format("{} / {}", p.textures, p.mips)}};
    }
    a.diagnostic_summary = std::format("{} warnings", p.warnings);
    auto time = style::seconds(p.elapsed);
    if (!map.empty() && p.meshes.requested)
        a.events.push_back({time,
                            std::format("{} vertices across {} available LODs",
                                        style::grouped(p.meshes.vertices), p.meshes.lods),
                            false, 3});
    auto component = [](unweave::Phase phase) {
        return phase == unweave::Phase::open ? 1 : phase == unweave::Phase::meshes ? 3 : 2;
    };
    if (run) {
        if (run->error) {
            ++r.errors;
            a.events.push_back(
                {time, r.activity + ": " + run->error->message, true, component(p.phase), true});
        }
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
