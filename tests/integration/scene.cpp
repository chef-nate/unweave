#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <unordered_set>
#include <unweave/run.hpp>

using namespace unweave::asset;

namespace {
void check_exceptions(Session& session) {
    auto single = [&](std::string_view path) {
        auto scene = session.read_scene(path);
        if (!scene)
            throw std::runtime_error(scene.error().message);
        return std::move(scene->levels.at(0));
    };
    auto find = [](const Level& level, std::string_view suffix) -> const Component& {
        auto it = std::ranges::find_if(
            level.components, [&](const auto& c) { return c.identity.path.ends_with(suffix); });
        if (it == level.components.end())
            throw std::runtime_error("Missing " + std::string(suffix));
        return *it;
    };
    const auto greybox = single("/Game/Maps/Bonsai/Bonsai_Greybox.Bonsai_Greybox");
    if (!greybox.issues.empty() ||
        std::ranges::count_if(greybox.components, [](const Component& c) {
            return !c.actor_export && c.identity.class_name == "ModelComponent" && c.world;
        }) != 3)
        throw std::runtime_error("Missing level-owned Bonsai model components");

    const auto range =
        single("/Game/Maps/Poveglia/Range_Art_Boathouse_hide.Range_Art_Boathouse_hide");
    const auto& debug =
        find(range, ".TargetPracticeDummy3.FogOfWarComponent.FogOfWarDebugComponent");
    const auto& weapon = find(range, ".TargetPracticeDummy3.Weapon");
    if (!debug.actor_export || debug.actor_export != weapon.actor_export ||
        weapon.socket != "R_Hand" || !weapon.relative || weapon.world || range.issues.size() != 1 ||
        !range.issues.front().contains("R_Hand"))
        throw std::runtime_error("Incorrect nested owner or skeletal attachment");

    const auto port = single("/Game/Maps/Port/Port_Mode_Alt8.Port_Mode_Alt8");
    const auto& snow = find(port, ".SM_Port_Snowflakes_2.StaticMeshComponent0");
    const auto& parent = find(port, ".SM_Port_Snowflakes_BoundMesh.StaticMeshComponent0");
    if (!port.issues.empty() || snow.parent_export != parent.identity.export_index ||
        !snow.absolute_location || !snow.absolute_scale || snow.absolute_rotation ||
        parent.world.value().scale != std::array<float, 3>{300, 150, 30} ||
        snow.world.value().translation != std::array<float, 3>{-5555, 1111, 111} ||
        snow.world->scale != std::array<float, 3>{1, 1, 1})
        throw std::runtime_error("Incorrect absolute channels on Port snowflakes");
}
} // namespace
bool check_scene(const Inputs& inputs) {
    constexpr auto world = "/Game/Maps/Ascent/Ascent.Ascent";
    auto session = Session::open(inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    if ((*session)->read_scene("/Game/Maps/Ascent/Ascent.Ascent:PersistentLevel"))
        throw std::runtime_error("Accepted a subobject as a world");

    const auto root = (*session)->read_scene(world);
    if (!root)
        throw std::runtime_error(root.error().message);
    if (root->levels.size() != 1 || root->levels.front().streams.size() != 43 ||
        std::ranges::any_of(root->levels.front().streams,
                            [](auto& s) { return s.level.has_value(); }))
        throw std::runtime_error("Unexpected persistent scope");

    check_exceptions(**session);
    const auto scene = (*session)->read_scene(world, Scope::referenced);
    if (!scene)
        throw std::runtime_error(scene.error().message);
    session->reset(); // All graph records must remain usable after close.
    std::size_t actors = 0, components = 0, attachments = 0;
    bool instances = false, inherited = false, cleared = false, hierarchy = false;
    bool scaffold = false, decal = false, shared = false;
    for (const auto& level : scene->levels) {
        if (!level.issues.empty())
            throw std::runtime_error(level.world.path + " " + level.issues.front());
        for (const auto& stream : level.streams) {
            const auto& target = scene->levels.at(stream.level.value());
            if (target.world.path != stream.world)
                throw std::runtime_error("Incorrect streamed world");
            shared |= stream.world.ends_with("/AuxiliaryZones.AuxiliaryZones");
        }
        std::unordered_set<int> owners, exports;
        for (const auto& a : level.actors)
            owners.insert(a.identity.export_index);
        for (const auto& c : level.components)
            exports.insert(c.identity.export_index);
        if (owners.size() != level.actors.size() || exports.size() != level.components.size())
            throw std::runtime_error("Duplicate actor or component");
        for (const auto& a : level.actors)
            if (a.root_export && !exports.contains(*a.root_export))
                throw std::runtime_error(a.identity.path);
        for (auto& m : level.meshes) {
            auto& c = level.components.at(m.component);
            if (c.identity.path.ends_with(".SpawnDomeAttacker_VisualOnly.StaticMesh1"))
                inherited = m.mesh_source &&
                            m.mesh_source->ends_with("SpawnDome_C:StaticMeshComponent_30") &&
                            m.overrides_source == m.mesh_source && m.overrides.size() == 1 &&
                            m.mesh.target.value().path.ends_with(".Sphere_NormalFlip");
            if (c.identity.path.ends_with(".CompassPOI_Base.Sphere"))
                cleared = m.mesh_source.value().empty() && !m.mesh.package_index &&
                          m.overrides_source.value().empty() && m.overrides.empty();
            if (c.identity.path.ends_with(
                    ".ModernTech_10_PanelSquareLarge_4.HierarchicalInstancedStaticMesh")) {
                const auto& root = m.clusters.at(0);
                hierarchy = m.built_instances == 4 && m.instances.size() == 4 &&
                            m.clusters.size() == 5 && m.sorted_instances.size() == 4 &&
                            root.first_instance == 0 && root.last_instance == 3 &&
                            root.first_child == 1 && root.last_child == 4 && root.has_scale;
            }
            if (!c.identity.path.ends_with(".AScaffold_3_ConcreteWallB_5.InstancedStaticMesh"))
                continue;
            auto& first = m.instances.at(0);
            instances = m.kind == MeshKind::instanced &&
                        m.mesh.target.value().path.ends_with(".AScaffold_3_ConcreteWallB") &&
                        m.instances.size() == 5 && m.lods.size() == 1 &&
                        m.lods.front().override_colors.empty() &&
                        m.overrides.at(0).target.value().path.contains("StoneBrickWall_B_M0_MI") &&
                        std::abs(first.local[12] - 432.64f) < .01f &&
                        std::abs(first.world.value()[12] - 6832.64f) < .01f &&
                        std::abs(first.world.value()[13] + 8512.536f) < .01f;
        }
        actors += owners.size();
        components += exports.size();
        for (const auto& c : level.components) {
            if (!c.actor_export || !owners.contains(*c.actor_export) ||
                (c.parent_export && !exports.contains(*c.parent_export)) ||
                c.relative.has_value() != c.world.has_value())
                throw std::runtime_error(c.identity.path);
            attachments += c.parent_export.has_value();
            if (c.identity.path.ends_with(".AScaffold_3_ConcreteWallB_5.InstancedStaticMesh")) {
                const auto& pos = c.world.value().translation;
                scaffold = c.identity.export_index == 201 && std::abs(pos[0] - 6400) < 0.01f &&
                           std::abs(pos[1] + 7800) < 0.01f && std::abs(pos[2] - 475) < 0.01f;
            }
            if (c.identity.path.ends_with(".DomeSpawnMarker_Attacker.Decal1")) {
                // -5 local Y, parent Y scale 75 and rotation to -Z, then the actor root.
                const auto& pos = c.world.value().translation;
                decal = c.parent_export == 573 && std::abs(pos[0] + 2595.64f) < 0.01f &&
                        std::abs(pos[1] + 4750) < 0.01f && std::abs(pos[2] - 472.834f) < 0.01f;
            }
        }
    }
    std::cout << scene->levels.size() << " levels, " << actors << " actors, " << components
              << " components, " << attachments << " attachments\n";
    return scene->levels.size() == 44 && actors == 7099 && components == 9621 &&
           attachments == 1481 && inherited && cleared && hierarchy && instances && scaffold &&
           decal && shared;
}
