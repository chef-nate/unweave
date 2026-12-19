#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <unweave/run.hpp>

using namespace unweave::asset;

bool check_meshes(const Inputs& inputs) {
    auto session = Session::open(inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    auto& s = **session;
    const auto path = "/Game/Environment/Ascent/Asset/Props/AScaffold/3/"
                      "AScaffold_3_ConcreteWallB.AScaffold_3_ConcreteWallB";
    auto mesh = s.read_mesh(path);
    if (!mesh)
        throw std::runtime_error(mesh.error().message);
    auto antenna = s.read_mesh("/Game/Environment/Asset/Props/ModernTech/1/"
                               "ModernTech_1_Antenna.ModernTech_1_Antenna");
    if (!antenna || antenna->lods.size() != 2 || !antenna->lods[0].available() ||
        antenna->lods[1].available() || antenna->lods[1].sections.empty() ||
        !antenna->lods[1].screen_size || antenna->lods[1].indices.source_bits)
        throw std::runtime_error("Unavailable LOD lost metadata or acquired invented geometry");
    if (s.read_mesh("/Game/Maps/Ascent/Ascent.Ascent"))
        throw std::runtime_error("Accepted a world as mesh");
    auto cable = s.read_mesh(
        "/Game/Environment/FoxTrot/Asset/Props/BoatShipCable/BoatShipCable_0.BoatShipCable_0");
    if (!cable || !cable->collision ||
        cable->issues != std::vector<std::string>{"Empty convex shape"} ||
        !cable->lods.at(0).available())
        throw std::runtime_error("Empty hull lost or rejected visual geometry");
    auto scene = s.read_scene("/Game/Maps/Ascent/Ascent_Art_A.Ascent_Art_A");
    if (!scene)
        throw std::runtime_error(scene.error().message);
    auto boats = s.read_scene(
        "/Game/Maps/HURM/HURM_Helix/HURM_Helix_ART_Background.HURM_Helix_ART_Background");
    if (!boats)
        throw std::runtime_error(boats.error().message);
    auto& background = boats->levels.front();
    auto boat = std::ranges::find_if(background.meshes, [&](auto& m) {
        return background.components.at(m.component)
            .identity.path.ends_with(".Boat_0_LongThaiA2.InstancedStaticMesh");
    });
    if (boat == background.meshes.end() || boat->instances.size() != 13 ||
        boat->custom_stride != 3 || boat->custom_values(13) ||
        std::abs(boat->custom_values(0).value().front() - .630757f) > .000001f ||
        std::abs(boat->custom_values(12).value().back() - .337164f) > .000001f)
        throw std::runtime_error("Unexpected boat custom data");
    std::stop_source stop;
    MeshProgress stats;
    auto partial = s.read_meshes(
        *scene, stop.get_token(),
        [&](auto& current) {
            stats = current;
            if (current.complete + current.partial >= 32)
                stop.request_stop();
        },
        8);
    if (partial.size() != 32 || stats.requested != 142 || stats.failed)
        throw std::runtime_error("Mesh cancellation");
    // A short batch after cancellation must publish both worker and caller results.
    Scene pair;
    auto& controls = pair.levels.emplace_back().meshes;
    controls.resize(2);
    controls[0].mesh.target = mesh->identity;
    controls[1].mesh.target = antenna->identity;
    auto parallel = s.read_meshes(pair, {}, [&](auto& current) { stats = current; }, 8);
    if (stats.complete != 1 || stats.partial != 1 || stats.failed ||
        parallel.at(path).value().lods.at(0).indices.values != mesh->lods.at(0).indices.values ||
        parallel.at(antenna->identity.path).value().lods.at(1).issues != antenna->lods.at(1).issues)
        throw std::runtime_error("Parallel mesh batch differs from individual reads");

    Scene conflict;
    auto& links = conflict.levels.emplace_back().meshes;
    links.resize(2);
    links[0].mesh.target = links[1].mesh.target = mesh->identity;
    ++links[1].mesh.target->export_index;
    auto rejected = s.read_meshes(conflict);
    if (rejected.size() != 1 || rejected.at(path) ||
        !rejected.at(path).error().message.contains("Conflicting"))
        throw std::runtime_error("Conflated distinct mesh origins");
    session->reset();
    const auto& l = mesh->lods.at(0);
    auto& section = l.sections.at(0);
    auto& material = mesh->materials.at(section.material_slot);
    if (!mesh->body_setup.target || mesh->body_setup.target->class_name != "BodySetup" ||
        !material.uv_info)
        throw std::runtime_error("Missing body setup or slot UV metadata");
    if (!material.uv_info->initialized ||
        std::abs(material.uv_info->local_densities[0] - 253.539f) > .001f)
        throw std::runtime_error("Unexpected slot UV density");
    auto frame = l.basis.at(0).unpack();
    ComponentLOD paint;
    paint.override_colors.resize(11);
    if (l.accepts_paint(paint))
        throw std::runtime_error("Accepted undersized paint");
    paint.override_colors.resize(12);
    if (!l.accepts_paint(paint))
        throw std::runtime_error("Rejected compatible paint");
    MeshComponent component{};
    component.overrides.resize(1);
    if (&mesh->material_for(component, section) != &material.material)
        throw std::runtime_error("Null override hid base material");
    component.overrides.front().package_index = -1;
    if (&mesh->material_for(component, section) != &component.overrides.front())
        throw std::runtime_error("Unresolved override hidden");
    std::cout << material.name << " " << material.material.target.value().path << " " << frame.z[0]
              << " " << frame.z[1] << " " << frame.z[2] << " " << frame.sign << '\n';
    return mesh->identity.path == path && mesh->bounds && mesh->lods.size() == 1 &&
           mesh->issues.empty() && l.available() && l.issues.empty() && l.positions.size() == 12 &&
           l.indices.values.size() == 18 && l.indices.source_bits == 16 && l.uv_channels == 2 &&
           l.uvs.size() == 24 && !l.full_precision_uvs && !l.high_precision_tangents &&
           l.colors.empty() && l.sections.size() == 1 && section.material_slot == 0 &&
           section.first_index == 0 && section.triangles == 6 && section.min_vertex == 0 &&
           section.max_vertex == 11 && material.material.target->path.contains("Concrete") &&
           frame.z == Vector3{0, 1, 0} && frame.sign == 1 && material.name == "lambert1";
}
