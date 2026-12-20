#include <algorithm>
#include <bit>
#include <iostream>
#include <stdexcept>
#include <unordered_set>
#include <unweave/run.hpp>

using namespace unweave::asset;

int check_application(const Inputs& inputs) {
    unweave::Request request{inputs,
                             unweave::world_path("ShooterGame/Content/Maps/Ascent/Ascent.umap")};
    std::stop_source stop;
    auto interrupted = unweave::run(request, stop.get_token(), [&](auto& p) {
        if (p.levels == 2)
            stop.request_stop();
    });
    if (interrupted.progress.status != unweave::Status::cancelled || interrupted.error ||
        interrupted.progress.levels != 2)
        return 1;
    request.workers = 8;
    auto result = unweave::run(request);
    auto& p = result.progress;
    bool art = false, fog = false, sky = false;
    for (auto& l : result.scene.levels) {
        if (l.world.path.ends_with(".Ascent_Art_A")) {
            size_t hits = 0;
            for (auto& m : l.meshes)
                if (!m.lods.empty())
                    hits += l.builds.contains(m.lods.front().build_id);
            auto& map = l.builds.at("5FE5336541D5BE5096CDC4BA1D8EECF8").lightmap.value();
            art = hits == 206 && l.builds.size() == 231 && map.scale && map.bias &&
                  map.scales.size() == 4 && map.adds.size() == 4 &&
                  map.textures.at(0).target.value().path.ends_with(":HQ_Lightmap0_14") &&
                  map.ao.target.value().path.ends_with(":AOMaterialMask0_14");
        }
        for (auto& [id, fields] : l.environment)
            for (auto& f : fields) {
                if (f.name == "FogDensity")
                    fog |= std::get<float>(f.value) == 0.2f;
                if (f.name == "Cubemap")
                    sky |= std::get<ObjectLink>(f.value).target.value().path.ends_with(
                        ".AscentSkyMixSmall_CubeMap");
            }
    }
    if (!art || !fog || !sky || p.registries != 41 || p.lit_lods != 5036 || p.unsupported_fields)
        return 1;
    if (result.error || p.workers != 8 || p.levels != 44 || p.actors != 7099 ||
        p.components != 9621 || p.traversal <= 0 || p.opening <= 0 || p.geometry <= 0 ||
        p.placements != 9983 || p.instances != 6136 || p.materials != 771 || p.resources != 1848 ||
        p.failed_assets || p.meshes.bodies != 1237 || p.meshes.boxes != 55 ||
        p.meshes.capsules != 2 || p.meshes.convex != 544 || p.meshes.convex_vertices != 12327 ||
        p.meshes.opaque != 1225 || p.textures != 1090 || p.meshes.complete != 1032 ||
        p.meshes.partial != 205 || p.meshes.failed || p.meshes.lods != 1250 ||
        p.meshes.vertices != 1106981 || p.meshes.triangles != 860640 ||
        result.geometry.size() != 1237 || p.status != unweave::Status::partial)
        return 1;
    size_t painted = 0, overrides = 0;
    bool roof = false, tree = false, foundation = false;
    for (auto& l : result.scene.levels)
        for (auto& m : l.meshes) {
            if (!m.mesh.target)
                continue;
            auto& mesh = result.geometry.at(m.mesh.target->path).value();
            auto& lod = mesh.lods.at(0);
            if (mesh.identity.path.ends_with(".Roof_1_GalleryModularRoofA")) {
                std::unordered_set<int> alpha;
                std::unordered_set<uint32_t> colors;
                for (auto c : lod.colors) {
                    alpha.insert(c.a);
                    colors.insert(std::bit_cast<uint32_t>(c));
                }
                roof = lod.colors.size() == 1185 && alpha.size() == 242 && colors.size() == 248;
            }
            if (mesh.identity.path.ends_with(".Shell_1_AtkSpawnBFoundation")) {
                auto& paint = m.lods.at(0);
                if (!lod.accepts_paint(paint) || lod.colors.size() != 958 ||
                    paint.override_colors.size() != 958 ||
                    std::ranges::equal(lod.colors, paint.override_colors, {}, &Color::a,
                                       &Color::a) ||
                    !std::ranges::any_of(lod.colors, [](auto c) {
                        return c.r == 128 && c.g == 140 && c.b == 128 && c.a == 0;
                    }))
                    throw std::runtime_error("Unexpected foundation paint");
                foundation = true;
            }
            if (mesh.identity.path.ends_with(".Tree_2_ArborvitaeLeaves"))
                tree = lod.uv_channels >= 3;
            if (!m.lods.empty() && !m.lods.front().override_colors.empty() &&
                lod.accepts_paint(m.lods.front()))
                ++painted;
            if (l.components.at(m.component)
                    .identity.path.ends_with(".AScaffold_3_ConcreteWallB_5.InstancedStaticMesh"))
                overrides += mesh.material_for(m, lod.sections.at(0))
                                 .target.value()
                                 .path.contains("StoneBrickWall_B_M0_MI");
        }
    std::cout << "Ascent paint " << painted << " overrides " << overrides << " roof " << roof
              << " tree " << tree << '\n';
    if (!roof || !tree || !foundation || painted != 593 || overrides != 1)
        return 1;
    auto session = Session::open(inputs);
    if (!session)
        return 1;
    auto failure = unweave::run(**session, {.world = "/Game/Missing.Missing"});
    if (failure.progress.status != unweave::Status::failed || !failure.error ||
        !failure.error->message.contains("/Game/Missing.Missing"))
        return 1;
    // A local lookup failure must leave the mount usable with the normal defaults.
    auto next = unweave::run(**session, {.world = "/Game/Maps/Init/Init.Init"});
    return next.progress.status == unweave::Status::complete && next.progress.levels == 1 &&
                   next.progress.scope == (unweave::shader_available
                                               ? unweave::ShaderScope::materials
                                               : unweave::ShaderScope::none)
               ? 0
               : 1;
}
