#include <format>
#include <iostream>
#include <unweave/run.hpp>

int main(int argc, char** argv) {
    auto request = unweave::arguments(argc, argv);
    if (!request) {
        std::cerr << request.error() << '\n';
        return 2;
    }
    auto result = unweave::run(*request);
    auto& p = result.progress;
    if (result.error) {
        std::cerr << p.phase_name() << " failed: " << result.error->message << '\n';
        return 1;
    }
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
    } else if (request->world.empty()) {
        for (auto& c : result.inventory.containers)
            std::cout << c.name << " " << c.packages.size() << " packages\n";
        for (auto& m : result.inventory.maps)
            std::cout << m << '\n';
        std::cout << std::format("{} mounted containers, {} packages, {} game map packages\n",
                                 p.containers, p.packages, p.maps);
        const auto& t = result.inventory.elapsed;
        std::cout << std::format("Host {}, initialize {}, mount {}, discover {}\n", t.hosting,
                                 t.initialization, t.mounting, t.discovery);
    } else {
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
    std::cout << std::format(
        "Open {:.3f}s, discover {:.3f}s, levels {:.3f}s, meshes {:.3f}s, total {:.3f}s\n",
        p.opening, p.discovery, p.traversal, p.geometry, p.elapsed);
}
