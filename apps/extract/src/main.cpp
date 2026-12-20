#include <format>
#include <iostream>
#include <unweave/run.hpp>

static void print(const unweave::Run& result) {
    auto& p = result.progress;
    if (!p.world.empty())
        std::cout << "Map " << p.world << "\n";
    if (result.error)
        std::cerr << p.world << " " << p.phase_name() << " failed: " << result.error->message
                  << '\n';
    if (result.texture) {
        auto& t = *result.texture;
        std::cout << std::format("{} ({}) {} {}x{} {} slices, {} mips, sRGB {}\n", t.identity.path,
                                 t.identity.container, t.format, t.width, t.height, t.slices,
                                 t.mips.size(), t.srgb);
        for (size_t i = 0; i < t.mips.size(); ++i) {
            auto& m = t.mips[i];
            std::cout << std::format("Mip {} {}x{}x{} {} bytes flags {:#x}\n", i, m.width, m.height,
                                     m.depth, m.elements, m.bulk_flags);
        }
        for (auto& issue : result.diagnostics)
            std::cerr << issue.message << '\n';
        std::cout << std::format(
            "Read {:.6f}s, decode {:.6f}s, payload {} bytes, decoded slice 0 {} bytes\n",
            p.texture_read, p.decoding, t.payload.size(),
            result.image ? result.image->pixels.size() : 0);
    } else if (p.phase == unweave::Phase::discover && !result.error) {
        for (auto& c : result.inventory.containers)
            std::cout << c.name << " " << c.packages.size() << " packages\n";
        for (auto& m : result.inventory.maps)
            std::cout << m << '\n';
        std::cout << std::format("{} mounted containers, {} packages, {} game map packages\n",
                                 p.containers, p.packages, p.maps);
        const auto& t = result.inventory.elapsed;
        std::cout << std::format("Host {}, initialize {}, mount {}, discover {}\n", t.hosting,
                                 t.initialization, t.mounting, t.discovery);
    } else if (!p.world.empty()) {
        for (auto& issue : result.diagnostics)
            std::cerr << issue.message << '\n';
        std::cout << std::format("{} materials, {} parameters, {} resources ({:.3f}s), {} "
                                 "textures, {} mips ({:.3f}s), {} failed assets\n",
                                 p.materials, p.parameters, p.resources, p.material_read,
                                 p.textures, p.mips, p.texture_metadata, p.failed_assets);
        std::cout << std::format("{} registries, {} builds, {} linked LODs, {} environment "
                                 "objects, {} unsupported fields\n",
                                 p.registries, p.builds, p.lit_lods, p.environment,
                                 p.unsupported_fields);
        std::cout << std::format("{} archives, {} shader maps, {} outputs, {} groups, {} PSOs, {} "
                                 "matched resources ({:.3f}s)\n",
                                 p.archives, p.shader_maps, p.outputs, p.groups, p.psos,
                                 p.matched_resources, p.shader_read);
        auto& m = p.meshes;
        std::cout << std::format("{} bodies, {} boxes, {} spheres, {} capsules, {} hulls ({} "
                                 "vertices), {} opaque physics payloads\n",
                                 m.bodies, m.boxes, m.spheres, m.capsules, m.convex,
                                 m.convex_vertices, m.opaque);
        std::cout << std::format(
            "{} meshes ({} complete, {} partial, {} failed), {} LODs, {} sections, {} vertices, {} "
            "triangles, {} MiB managed mesh allocations\n",
            m.requested, m.complete, m.partial, m.failed, m.lods, m.sections, m.vertices,
            m.triangles, m.allocated_bytes >> 20);
        std::cout << std::format("{} placements, {} source instances, {} unassigned components\n",
                                 p.placements, p.instances, p.unassigned);
        std::cout << std::format("{} levels, {} actors, {} components, {} warnings\n", p.levels,
                                 p.actors, p.components, p.warnings);
    }
#ifdef UNWEAVE_WITH_SHADER
    if (p.phase == unweave::Phase::analysis) {
        auto& a = p.analysis;
        auto& out = result.analysis;
        std::cout << std::format(
            "{} memberships, {} entries, {} processed, {} groups read, {} entry failures\n{} "
            "unique programs, {} parsed, {} verified, {} legacy overrides, {} decoded, {} "
            "unsupported, {} malformed\n{} complete components, {} partial in {} programs, {} "
            "discard sites, {} issues\nSTAT {} available, {} missing, {} failed\n{} graph bytes, "
            "{} retained\n",
            a.memberships, a.selected, a.processed, a.groups, a.failed_entries, a.unique, a.parsed,
            a.verified, a.legacy, a.decoded, a.unsupported, a.malformed, a.complete, a.partial,
            a.affected, a.discards, a.issues, a.reflected, a.missing, a.invalid_stat, a.graph_bytes,
            a.retained_bytes);
        std::cout << std::format(
            "{} exact container reuses, {} unchecked STAT, {} verification failures\n", a.reused,
            a.unchecked_stat, a.verification_failures);
        std::cout << std::format("{} VS/PS programs without output components, {} partial discard "
                                 "sites, {} programs with "
                                 "unresolved combined discard, {} entries with diagnostics\n",
                                 a.no_outputs, a.partial_discards, a.unresolved_discard,
                                 a.entry_warnings);
        auto& t = a.traces;
        std::cout << std::format(
            "Components with runtime inputs {}, validity conditions {}, bounds {}, termination {}\n"
            "{} resource stores, {} partial\n",
            t.runtime, t.conditional, t.bounds, t.termination, t.effects.stores,
            t.effects.partial_stores);
        for (auto& [name, n] : out.profiles) {
            std::cout << std::format(
                "Profile {} {} programs, {} entries, {} decoded, {} unsupported, {} malformed, {} "
                "complete components, {} partial in {} programs\n",
                name, n.programs, n.entries, n.decoded, n.unsupported, n.malformed, n.complete,
                n.partial, n.affected);
            auto& e = n.effects;
            if (e.sites() || e.empty)
                std::cout << std::format(
                    "  Static effects {} complete, {} partial, {} runtime, {} conditional, {} "
                    "incomplete programs ({} empty) · stores {} ({} partial), emits {}, cuts {}, "
                    "emitted components {} ({} partial)\n",
                    e.sites() - e.partial(), e.partial(), e.runtime, e.conditional, e.incomplete,
                    e.empty, e.stores, e.partial_stores, e.emits, e.cuts, e.emitted,
                    e.partial_emitted);
            if (name.starts_with("cs_"))
                std::cout << std::format(
                    "  Compute programs {} complete, {} mixed, {} all effects partial\n",
                    n.decoded - e.incomplete, e.mixed, e.all_partial);
            if (name.starts_with("cs_"))
                std::cout << std::format(
                    "  Resource atomics {} ({} partial), {} effects with cross-invocation gaps\n"
                    "  Wave calls {}, barriers {}, shared loads {}, stores {}, atomics {}\n",
                    e.atomics, e.partial_atomics, e.cross_invocation, e.waves, e.barriers,
                    e.shared_loads, e.shared_stores, e.shared_atomics);
        }
        for (auto& [name, n] : out.layouts)
            std::cout << "Layout " << name << " " << n << "\n";
        for (auto& [name, n] : out.storage)
            std::cout << "Storage " << name << " " << n << "\n";
        for (auto& [message, count] : out.causes) {
            auto& e = out.entries[count.example];
            auto& archive = result.shaders->archives[e.archive];
            std::cout << std::format("{} occurrences, {} program cases, {} entry cases, {} "
                                     "affected components, {} effects · {} [{}:{} {}]\n",
                                     count.occurrences, count.programs, count.entries,
                                     count.outputs, count.effects, message, e.archive, e.index,
                                     archive.shaders[e.index].hash);
        }
        std::cout << std::format("Wall catalog {:.4f}s, analysis {:.4f}s ({:.1f} programs/s) "
                                 "including selection {:.4f}s and group reads {:.4f}s. Worker sums "
                                 "import {:.4f}s, trace {:.4f}s, reflection {:.4f}s\n",
                                 p.shader_read, a.elapsed, a.elapsed ? a.finished / a.elapsed : 0,
                                 a.selection, a.reading, a.imports, a.tracing, a.reflection);
    }
#endif
    std::cout << std::format(
        "Open {:.3f}s, discover {:.3f}s, levels {:.3f}s, meshes {:.3f}s, total {:.3f}s\n",
        p.opening, p.discovery, p.traversal, p.geometry, p.elapsed);
    constexpr std::array labels{"running", "complete", "partial", "cancelled", "failed"};
    std::cout << std::format("Status {} · {} workers · {} warnings, {} errors\n",
                             labels[int(p.status)], p.workers, p.warnings, p.errors())
              << std::flush;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "unweave-extract " << unweave::usage;
        return 0;
    }
    auto request = unweave::arguments(argc, argv);
    if (!request) {
        std::cerr << request.error() << '\n';
        return 2;
    }
    auto result = unweave::run(*request, {}, {}, print);
    if (result.items.empty())
        print(result);
    else {
        size_t failed = 0, partial = 0;
        for (auto& item : result.items) {
            failed += item.progress.status == unweave::Status::failed;
            partial += item.progress.status == unweave::Status::partial;
        }
        auto& p = result.progress;
        std::cout << std::format("{} of {} primary maps, {} partial, {} failed. Open {:.3f}s, "
                                 "discover {:.3f}s, total {:.3f}s\n",
                                 result.items.size(), p.total, partial, failed, p.opening,
                                 p.discovery, p.elapsed);
        if (failed)
            return 1;
    }
    return result.error ? 1 : 0;
}
