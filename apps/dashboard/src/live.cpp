#include "widgets/report.hpp"
#include <algorithm>
#include <dashboard/live.hpp>
#include <format>
#include <map>
#include <unordered_map>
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
Explorer shader_results(const unweave::Run& run) {
    Explorer x;
#ifdef UNWEAVE_WITH_SHADER
    if (run.progress.phase != unweave::Phase::analysis)
        return x;
    x.shaders = true;
    auto& data = run.analysis;
    std::vector<size_t> uses(data.entries.size());
    for (auto& map : data.maps)
        for (auto& member : map.members)
            ++uses[member.entry];
    x.records.reserve(data.entries.size());
    for (size_t i = 0; i < data.entries.size(); ++i) {
        auto& e = data.entries[i];
        auto& archive = run.shaders->archives[e.archive];
        auto& row = archive.shaders[e.index];
        auto* program = e.program ? &data.programs[*e.program] : nullptr;
        std::string status = "Pending", name = "Unknown", detail, reason = e.error;
        if (e.processed) {
            status = "Failed";
            if (program) {
                name = unweave::profile(program->stage, program->model);
                if (reason.empty())
                    reason = program->error;
                if (program->unsupported)
                    status = "Unsupported";
                else if (reason.empty()) {
                    status = program->partial || program->unresolved_discard ||
                                     program->traces.effects.incomplete
                                 ? "Partial"
                             : !program->gaps.empty() ? "Issues"
                             : !e.diagnostics.empty() ? "Metadata"
                                                      : "Complete";
                    detail = std::format("P{} · {} complete, {} partial, {} discards ({} partial)",
                                         *e.program, program->complete, program->partial,
                                         program->discards, program->partial_discards);
                    auto& t = program->traces;
                    detail += std::format(" · {} runtime, {} conditional ({} bounds, {} "
                                          "termination) · {} resource writes ({} partial)",
                                          t.runtime, t.conditional, t.bounds, t.termination,
                                          t.effects.stores, t.effects.partial_stores);
                    auto& effects = t.effects;
                    if (program->stage > 1)
                        detail = std::format(
                            "P{} · {} static effects, {} partial · {} runtime, {} conditional · {} "
                            "stores, {} emits, {} cuts, {} emitted components ({} partial)",
                            *e.program, effects.sites(), effects.partial(), effects.runtime,
                            effects.conditional, effects.stores, effects.emits, effects.cuts,
                            effects.emitted, effects.partial_emitted);
                    if (program->stage == uint32_t(unweave::shader::Stage::compute))
                        detail += std::format(
                            " · {} atomics ({} partial), {} wave calls, {} barriers · "
                            "shared loads / stores / atomics {} / {} / {} · "
                            "{} effects with cross-invocation gaps",
                            effects.atomics, effects.partial_atomics, effects.waves,
                            effects.barriers, effects.shared_loads, effects.shared_stores,
                            effects.shared_atomics, effects.cross_invocation);
                    if (effects.empty)
                        reason = "No observable effect";
                    for (auto& [message, gap] : program->gaps) {
                        if (!reason.empty())
                            reason += " · ";
                        reason += std::format("{} ({} sites, {} components)", message, gap.sites,
                                              gap.components.size());
                        if (gap.effects)
                            reason += std::format(" · affects {} effects", gap.effects);
                        if (gap.discard)
                            reason += " · affects discard";
                        for (auto c : gap.components)
                            reason += std::format(" {}[{}].{}", c.element, c.row, c.column);
                    }
                }
            }
            for (auto& d : e.diagnostics) {
                if (!reason.empty())
                    reason += " · ";
                reason += d;
            }
        }
        if (detail.empty())
            detail = reason;
        constexpr std::array reflection{"absent", "unchecked", "available", "failed"};
        x.records.push_back(
            {row.hash, name, status, detail, uses[i],
             std::format("{}:{} group {} · {}", e.archive, e.index, row.group, archive.path),
             e.container, reason, "", std::format("STAT {}", reflection[int(e.stat)]),
             std::format("{} memberships, {} PSO stages · STAT {}", uses[i], e.states.size(),
                         reflection[int(e.stat)])});
    }
    x.refresh();
#endif
    return x;
}

Report report(const unweave::Progress& p, const std::string& map, const unweave::Run* run) {
    Report r;
    r.scope = map.empty() ? "Discovery" : map.substr(map.rfind('/') + 1);
    if (auto dot = r.scope.find('.'); dot != std::string::npos)
        r.scope.resize(dot);
    bool standalone =
        p.scope == unweave::ShaderScope::audit || p.scope == unweave::ShaderScope::member;
    if (p.item)
        r.scope = std::format("{}/{} · {}", p.item, p.total, r.scope);
    if (standalone)
        r.scope = p.scope == unweave::ShaderScope::audit ? "SM6 audit" : "SM6 member";
    r.activity = p.phase_name();
    r.workers = p.workers;
    r.levels = p.levels;
    r.actors = p.actors;
    r.instances = p.instances;
    r.warnings = p.warnings;
    r.errors = p.errors();
    auto& a = r.stages[int(Page::assets)];
    constexpr std::array states{Result::running, Result::complete, Result::partial,
                                Result::cancelled, Result::failed};
    if (run && !run->items.empty()) {
        auto& overview = r.stages[int(Page::overview)];
        r.scope = "All primary maps";
        r.activity = "[ ] Review maps";
        overview.result = states[int(p.status)];
        overview.elapsed = p.elapsed;
        r.errors = 0;
        size_t partial = 0, failed = 0, programs = 0;
        a.result = Result::complete;
        a.elapsed = p.opening + p.discovery;
        a.phases = {{"Open", p.opening, ""}, {"Discover", p.discovery, ""}};
        for (auto& item : run->items) {
            auto& q = item.progress;
            auto summary = report(q, q.world);
            auto& assets = summary[Page::assets];
            auto& shaders = summary[Page::shaders];
            partial += q.status == unweave::Status::partial;
            failed += q.status == unweave::Status::failed;
            r.errors += q.errors();
            r.warnings += q.warnings;
            r.levels += q.levels;
            r.actors += q.actors;
            r.instances += q.instances;
            a.elapsed += assets.elapsed;
            if (assets.result != Result::complete)
                a.result = Result::partial;
            auto event = std::format("{} · {} warnings, {} errors · {}", summary.scope, q.warnings,
                                     q.errors(), style::result_text(states[int(q.status)]));
            if (item.error)
                event += " · " + item.error->message;
            overview.events.push_back(
                {style::seconds(q.elapsed), event, q.warnings > 0, 0, q.errors() > 0});
            if (shaders.available()) {
                auto& stage = r.stages[int(Page::shaders)];
                if (!stage.available())
                    stage.result = Result::complete;
                if (shaders.result != Result::complete)
                    stage.result = Result::partial;
                stage.elapsed += shaders.elapsed;
                programs += summary.shaders.total;
                stage.events.push_back(
                    {style::seconds(shaders.elapsed),
                     summary.scope + " · " + std::to_string(summary.shaders.done) + " decoded"});
            }
        }
        a.phases.push_back({"Maps", a.elapsed - p.opening - p.discovery, ""});
        a.events = overview.events;
        auto& stage = r.stages[int(Page::shaders)];
        if (stage.available()) {
            stage.phases = {{"Analysis", stage.elapsed, ""}};
            stage.counts = {{"Programs summed per map", style::grouped(programs)}};
        }
        if (p.status == unweave::Status::cancelled) {
            if (run->items.back().progress.phase == unweave::Phase::analysis)
                stage.result = Result::cancelled;
            else
                a.result = Result::cancelled;
        }
        overview.counts = a.counts = {
            {"Maps visited / selected", std::format("{} / {}", run->items.size(), p.total)},
            {"Partial / failed", std::format("{} / {}", partial, failed)},
            {"Levels", style::grouped(r.levels)},
            {"Programs summed per map", style::grouped(programs)}};
        return r;
    }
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
    } else if (standalone) {
        a.phases.push_back({"Shader data", p.shader_read, "Shaders"});
        a.counts = {{"Archives", style::grouped(p.archives)},
                    {"Archive entries", style::grouped(p.outputs)},
                    {"Groups", style::grouped(p.groups)}};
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
    auto component = [standalone](unweave::Phase phase) {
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
            return standalone ? 2 : 6;
        default:
            return 2;
        }
    };
    if (run) {
        if (run->error && p.phase != unweave::Phase::analysis) {
            a.events.push_back(
                {time, r.activity + ": " + run->error->message, true, component(p.phase), true});
        }
        std::map<std::pair<int, std::string>, size_t> totals;
        for (auto& issue : run->diagnostics)
            if (issue.phase != unweave::Phase::analysis)
                ++totals[{component(issue.phase),
                          issue.cause.empty()
                              ? std::string(unweave::phase_names[int(issue.phase)]) +
                                    (issue.error ? " failure" : " warning")
                              : issue.cause}];
        for (auto& [key, count] : totals)
            if (count > 1)
                a.events.push_back(
                    {time, std::format("{} × {}", count, key.second), true, key.first});
        for (auto& issue : run->diagnostics)
            if (issue.phase != unweave::Phase::analysis)
                a.events.push_back(
                    {time, issue.message, true, component(issue.phase), issue.error});
    }
    if (p.phase != unweave::Phase::analysis)
        a.events.push_back(
            {time, r.activity + " · " + style::result_text(a.result), false, component(p.phase)});
    auto& overview = r.stages[int(Page::overview)];
    overview.result = a.result;
    overview.elapsed = p.elapsed;
    overview.diagnostic_summary = a.diagnostic_summary;
    overview.events = a.events;
    overview.counts = a.counts;
#ifdef UNWEAVE_WITH_SHADER
    if (p.phase == unweave::Phase::analysis) {
        auto& s = r.stages[int(Page::shaders)];
        auto& m = p.analysis;
        a.elapsed = p.elapsed - m.elapsed;
        a.result = p.warnings > m.association_warnings || p.meshes.failed || p.failed_assets
                       ? Result::partial
                       : Result::complete;
        a.diagnostic_summary = std::format("{} warnings", p.warnings - m.association_warnings);
        s.elapsed = m.elapsed;
        s.result = p.status == unweave::Status::partial || p.status == unweave::Status::complete
                       ? (m.limited() ? Result::partial : Result::complete)
                       : states[int(p.status)];
        s.diagnostic_summary = std::format("Issues {} · Partial components {} · Partial effects {}",
                                           m.issues, m.partial, m.traces.effects.partial());
        s.phases = {{"Select", m.selection, ""},
                    {"Groups", m.reading, ""},
                    {"Process", std::max(0., m.elapsed - m.selection - m.reading), ""}};
        s.counts = {
            {"Memberships", style::grouped(m.memberships)},
            {"Entries done / selected", std::format("{} / {}", m.processed, m.selected)},
            {"Programs done / found", std::format("{} / {}", m.finished, m.unique)},
            {"Decoded / unsupported", std::format("{} / {}", m.decoded, m.unsupported)},
            {"Malformed / entry errors", std::format("{} / {}", m.malformed, m.failed_entries)},
            {"Components full / partial", std::format("{} / {}", m.complete, m.partial)},
            {"Runtime / conditional",
             std::format("{} / {}", m.traces.runtime, m.traces.conditional)},
            {"Stores / partial",
             std::format("{} / {}", m.traces.effects.stores, m.traces.effects.partial_stores)},
            {"Discard sites / partial", std::format("{} / {}", m.discards, m.partial_discards)},
            {"STAT read / missing / failed",
             std::format("{} / {} / {}", m.reflected, m.missing, m.invalid_stat)}};
        auto& effects = m.traces.effects;
        if (effects.atomics || effects.cross_invocation) {
            s.counts.emplace_back("Atomics / partial",
                                  std::format("{} / {}", effects.atomics, effects.partial_atomics));
            s.counts.emplace_back("Cross-invocation gaps",
                                  style::grouped(effects.cross_invocation));
        }
        if (effects.emits || effects.cuts)
            s.counts.emplace_back(
                "Emits / cuts / partial",
                std::format("{} / {} / {}", effects.emits, effects.cuts, effects.partial_streams));
        r.shaders = {"Decoded programs", int(m.decoded), int(m.unique)};
        s.events.push_back(
            {time, std::format("Worker sums · import {:.3f}s, trace {:.3f}s, reflection {:.3f}s",
                               m.imports, m.tracing, m.reflection)});
        s.events.push_back(
            {time, std::format("{} programs with unresolved discard · {} entries with diagnostics",
                               m.unresolved_discard, m.entry_warnings)});
        if (run) {
            for (auto& issue : run->diagnostics)
                if (issue.phase == unweave::Phase::analysis)
                    s.events.push_back({time, issue.message, true, 0, issue.error});
            for (auto& [name, n] : run->analysis.profiles) {
                s.events.push_back({time, std::format("{} · {} programs, {} decoded, {} partial "
                                                      "components · {} effects, {} partial",
                                                      name, n.programs, n.decoded, n.partial,
                                                      n.effects.sites(), n.effects.partial())});
                if (name.starts_with("cs_"))
                    s.events.push_back(
                        {time, std::format("{} complete, {} mixed, {} all effects partial",
                                           n.decoded - n.effects.incomplete, n.effects.mixed,
                                           n.effects.all_partial)});
            }
            for (auto& [message, count] : run->analysis.causes) {
                auto& e = run->analysis.entries[count.example];
                auto& row = run->shaders->archives[e.archive].shaders[e.index];
                s.events.push_back(
                    {time,
                     std::format("{} × {} · {} components · {} effects · {}", count.occurrences,
                                 message, count.outputs, count.effects, row.hash),
                     true});
            }
            if (run->error)
                s.events.push_back({time, run->error->message, true, 0, true});
        }
        overview.events.insert(overview.events.end(), s.events.begin(), s.events.end());
        overview.counts = {
            {"Memberships / entries", std::format("{} / {}", m.memberships, m.selected)},
            {"Decoded / unique programs", std::format("{} / {}", m.decoded, m.unique)},
            s.counts[5],
            s.counts[6]};
    }
#endif
    return r;
}
} // namespace dashboard
