#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <unweave/run.hpp>

using namespace unweave::asset;

namespace {
std::filesystem::path setting(const char* name) {
    auto value = std::getenv(name);
    return value ? value : "";
}

bool rejected(const Inputs& inputs, std::string_view reason) {
    auto result = Session::open(inputs);
    if (result || result.error().stage != Stage::initialization ||
        !result.error().message.contains(reason)) {
        std::cerr << "Expected failure for " << reason << ", got "
                  << (result ? "success" : result.error().message) << '\n';
        return false;
    }
    return true;
}

bool check_inputs() {
    const auto file = std::filesystem::path(__FILE__);
    const auto dir = file.parent_path();
    return rejected({dir, file, dir, file, {}}, "usmap") &&
           rejected({dir, file, file, dir, {}}, "Oodle") &&
           rejected({dir, file, file, file, {}}, "64 hex digits");
}

PackageInfo read(Session& session, std::string_view path) {
    auto result = session.read(path);
    if (!result)
        throw std::runtime_error(result.error().message);
    return std::move(*result);
}

void check_reads(Session& session) {
    constexpr auto basalt = "/Game/Environment/Infinity/WorldMaterials/Rock/M1/"
                            "Rock_M1_BasaltB_Blend_MI.Rock_M1_BasaltB_Blend_MI";
    constexpr auto ascent = "/Game/Maps/Ascent/Ascent";
    const auto map = read(session, "ShooterGame/Content/Maps/Ascent/Ascent.umap");
    if (map.selected || map.name != ascent || map.export_count != 258 || map.import_count != 111)
        throw std::runtime_error("Unexpected physical Ascent package");

    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto material = read(session, basalt);
        const auto& instance = material.selected.value();
        const auto& ref = instance.reference.value();
        if (material.package.id != 0x3CB6FDEF58052509ULL ||
            material.container != "pakchunk1-WindowsClient.utoc" ||
            instance.identity.path != basalt ||
            instance.identity.class_name != "MaterialInstanceConstant" ||
            instance.identity.export_index != 0 || instance.property_count != 9 ||
            ref.field != "Parent" || ref.target.class_name != "Material" ||
            ref.target.container != "pakchunk0-WindowsClient.utoc" ||
            ref.target.path != "/Game/Environment/Materials/BaseMats/EnvBaseMat/"
                               "BaseEnv_Blend_MAT_V4.BaseEnv_Blend_MAT_V4")
            throw std::runtime_error("Unexpected BasaltB export or parent import");
        if (attempt == 0) {
            auto parent = read(session, ref.target.path);
            if (parent.container != ref.target.container ||
                parent.selected.value().identity.export_index != ref.target.export_index ||
                parent.selected->identity.class_name != ref.target.class_name ||
                parent.selected->property_count != 16)
                throw std::runtime_error("Parent read disagrees with import");
        }
    }

    for (auto bad : {"/Game/Maps/Ascent/Absent", "/Game/Maps/Ascent/Ascent.Missing",
                     "/Game/Maps/Ascent/Ascent.PersistentLevel",
                     "/Game/Maps/Ascent/Ascent.Wrong:PersistentLevel"}) {
        auto result = session.read(bad);
        if (result || result.error().stage != Stage::reading ||
            !result.error().message.contains(bad))
            throw std::runtime_error(std::string("Expected contextual failure for ") + bad);
    }

    const auto package = read(session, ascent);
    const auto world = read(session, "/Game/Maps/Ascent/Ascent.Ascent");
    const auto& level = world.selected.value().reference.value();
    if (package.selected || package.package.id != map.package.id ||
        package.package.path != map.package.path ||
        world.selected->identity.class_name != "World" || level.field != "PersistentLevel" ||
        level.target.path != "/Game/Maps/Ascent/Ascent.Ascent:PersistentLevel" ||
        level.target.export_index != 128 || level.target.class_name != "Level" ||
        read(session, level.target.path).selected.value().identity.export_index !=
            level.target.export_index)
        throw std::runtime_error("Unexpected Ascent world or persistent level");

    constexpr auto component = "/Game/Maps/Ascent/Ascent_Art_A.Ascent_Art_A:PersistentLevel."
                               "AScaffold_3_ConcreteWallB_5.InstancedStaticMesh";
    auto inherited =
        read(session, "/Game/Maps/Ascent/Ascent_Greybox.Ascent_Greybox:PersistentLevel."
                      "SpawnDomeAttacker_VisualOnly.StaticMesh1");
    if (!inherited.selected.value().reference.value().target.path.ends_with(".Sphere_NormalFlip"))
        throw std::runtime_error("Missing inherited static mesh");
    const auto art = read(session, component);
    const auto& mesh = art.selected.value();
    if (mesh.identity.path != component || mesh.identity.export_index != 201 ||
        mesh.identity.class_name != "InstancedStaticMeshComponent" ||
        mesh.reference.value().field != "StaticMesh" ||
        mesh.reference->target.class_name != "StaticMesh")
        throw std::runtime_error("Unexpected Ascent scaffold component");
}

Inventory scan(const Inputs& inputs) {
    auto session = Session::open(inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    check_reads(**session);
    auto result = (*session)->discover();
    if (!result)
        throw std::runtime_error(result.error().message);
    return std::move(*result);
}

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
    auto partial = s.read_meshes(*scene, stop.get_token(), [&](auto& current) {
        stats = current;
        if (current.complete + current.partial >= 32)
            stop.request_stop();
    });
    if (partial.size() != 32 || stats.requested != 142 || stats.failed)
        throw std::runtime_error("Mesh cancellation");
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
           l.indices.values.size() == 18 && !l.indices.source_bits && l.uv_channels == 2 &&
           l.uvs.size() == 24 && !l.full_precision_uvs && !l.high_precision_tangents &&
           l.colors.empty() && l.sections.size() == 1 && section.material_slot == 0 &&
           section.first_index == 0 && section.triangles == 6 && section.min_vertex == 0 &&
           section.max_vertex == 11 && material.material.target->path.contains("Concrete") &&
           frame.z == Vector3{0, 1, 0} && frame.sign == 1 && material.name == "lambert1";
}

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

int rss(std::string_view field = "VmRSS:") {
    std::ifstream status("/proc/self/status");
    std::string key;
    while (status >> key) {
        if (key == field) {
            int kb = 0;
            status >> kb;
            return kb / 1024;
        }
        std::getline(status, key);
    }
    return 0;
}

std::string folded(std::string path) {
    for (auto& c : path)
        c = std::tolower(static_cast<unsigned char>(c));
    return path;
}

// Optional snapshot validation. All data comes from the same public session calls.
bool cohort(const Inputs& inputs) {
    using Clock = std::chrono::steady_clock;
    auto session = Session::open(inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    auto inventory = (*session)->discover();
    if (!inventory)
        throw std::runtime_error(inventory.error().message);
    auto elapsed = inventory->elapsed;
    std::vector<std::string> maps;
    for (const auto& container : inventory->containers)
        for (const auto& package : container.packages) {
            if (!package.path.ends_with(".umap"))
                continue;
            std::string map = package.path;
            if (map.starts_with("ShooterGame/Content/"))
                map.replace(0, std::string_view("ShooterGame/Content/").size(), "/Game/");
            else if (map.starts_with("Engine/Content/"))
                map.replace(0, std::string_view("Engine/Content/").size(), "/Engine/");
            else
                throw std::runtime_error("Unknown map mount " + map);
            map.resize(map.size() - 5);
            maps.push_back(map + "." + map.substr(map.rfind('/') + 1));
        }
    inventory->containers.clear();
    std::ranges::sort(maps);
    auto start = Clock::now();
    read(**session, "/Game/Maps/Init/Init");
    auto warm = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    std::cout << "host/init/mount/discover/first virtual package ms "
              << elapsed.hosting.count() / 1000000 << " "
              << elapsed.initialization.count() / 1000000 << " "
              << elapsed.mounting.count() / 1000000 << " " << elapsed.discovery.count() / 1000000
              << " " << warm.count() << " RSS MiB " << rss() << '\n';
    bool ok = true;
    for (int pass = 0; pass < 2; ++pass) {
        std::unordered_set<std::string> sampled;
        std::unordered_map<std::string, size_t> formats;
        std::unordered_set<std::string> seen;
        size_t inherited_meshes = 0, inherited_overrides = 0, clusters = 0, culls = 0,
               visibility = 0;
        std::cout << "mesh name placed instances hism custom paint null requested partial failed "
                     "available unavailable wide sections vertices triangles ms "
                     "allocated_MiB RSS_MiB peak_MiB\n";
        std::cout << "world unique occurrences streams actors components links depth sockets "
                     "absolute moved nested cross issues nulls other models ms RSS_MiB\n";
        auto run = [&](const std::string& path) {
            auto result = unweave::run_map(**session, path);
            if (result.error) {
                std::cerr << result.error->message << '\n';
                ok = false;
                return;
            }
            auto& p = result.progress;
            for (auto& l : result.scene.levels)
                for (auto& [id, fields] : l.environment)
                    for (auto& field : fields)
                        if (!field.unsupported.empty())
                            std::cout << "unsupported " << field.name << " " << field.unsupported
                                      << "\n";
            for (auto& [path, t] : result.textures)
                if (t) {
                    ++formats[t->format.empty() ? t->identity.class_name : t->format];
                    if (!t->mips.empty() &&
                        sampled.insert(t->format + " " + t->identity.class_name).second) {
                        auto mip = (*session)->read_texture(path, 0);
                        if (!mip)
                            throw std::runtime_error(mip.error().message);
                        auto surface = decode(*mip);
                        if (!surface)
                            throw std::runtime_error(surface.error().message);
                        std::cout << "surface " << path << " " << t->format << " " << t->slices
                                  << " " << surface->pixels.size() << "\n";
                    }
                }
            auto* scene = &result.scene;
            auto& geometry = result.geometry;
            auto& stats = p.meshes;
            auto mesh_ms = p.geometry * 1000;
            auto ms = std::chrono::duration<double, std::milli>(p.traversal * 1000);
            std::cout << "assets " << path << " " << p.materials << " " << p.textures << " "
                      << p.resources << " " << p.matched_resources << " " << p.failed_assets << " "
                      << p.builds << " " << p.lit_lods << " " << p.environment << " "
                      << p.unsupported_fields << " " << stats.bodies << " " << stats.opaque << " "
                      << p.elapsed << " " << p.material_read << " " << p.texture_metadata << " "
                      << p.shader_read << "\n";
            for (auto& d : result.diagnostics)
                if (d.phase >= unweave::Phase::materials)
                    std::cerr << path << " " << d.message << '\n';
            ok &= !p.failed_assets && p.archives == 28 && p.resources == p.matched_resources;
            auto memory = rss();
            auto name = path.substr(path.rfind('.') + 1);
            size_t placed = 0, instances = 0, hism = 0, custom = 0, paint = 0, missing_mesh = 0,
                   unavailable = 0, wide = 0;
            for (auto& l : scene->levels)
                for (auto& m : l.meshes) {
                    placed += m.placement_count();
                    inherited_meshes += m.mesh_source && !m.mesh_source->empty() && m.mesh.target;
                    inherited_overrides +=
                        m.overrides_source && !m.overrides_source->empty() && !m.overrides.empty();
                    clusters += m.clusters.size();
                    culls += m.start_cull_distance || m.end_cull_distance;
                    visibility += m.visible || m.hidden_in_game || m.render_in_main_pass;
                    instances += m.instances.size();
                    hism += m.kind == MeshKind::hierarchical;
                    custom += m.custom_data.size();
                    ok &= m.issues.empty();
                    if (!m.custom_data.empty()) {
                        for (size_t i = 0; i < m.instances.size(); ++i) {
                            auto values = m.custom_values(i).value();
                            ok &= values.data() == m.custom_data.data() + i * values.size();
                            ok &= std::ranges::all_of(values,
                                                      [](float v) { return std::isfinite(v); });
                        }
                        std::cout << "custom " << l.components.at(m.component).identity.path
                                  << " instances " << m.instances.size() << " stride "
                                  << m.custom_stride.value() << " first " << m.custom_data.front()
                                  << " last " << m.custom_data.back() << '\n';
                    }
                    for (auto& instance : m.instances)
                        ok &= instance.world.has_value() ==
                              l.components.at(m.component).world.has_value();
                    missing_mesh += m.mesh.package_index == 0;
                    for (auto& lod : m.lods)
                        paint += !lod.override_colors.empty();
                    for (auto& issue : m.issues)
                        std::cerr << name << " " << l.components.at(m.component).identity.path
                                  << " " << issue << '\n';
                    if (m.mesh.target && !geometry.contains(m.mesh.target->path))
                        ok = false;
                }
            for (auto& [key, mesh] : geometry) {
                if (!mesh) {
                    std::cerr << mesh.error().message << '\n';
                    ok = false;
                    continue;
                }
                if (mesh->identity.path != key ||
                    std::ranges::any_of(mesh->issues,
                                        [](auto& issue) { return issue != "Empty convex shape"; }))
                    ok = false;
                if (mesh->lods.empty() || !mesh->lods.front().available()) {
                    std::cerr << "Missing base geometry " << key << '\n';
                    ok = false;
                }
                for (auto& issue : mesh->issues)
                    std::cerr << name << " " << key << " " << issue << '\n';
                for (auto& lod : mesh->lods) {
                    wide += lod.indices.source_bits.has_value();
                    if (lod.indices.source_bits)
                        ok &= *lod.indices.source_bits == 32 &&
                              std::ranges::max(lod.indices.values) > 65535;
                    if (lod.available())
                        ok &= lod.issues.empty();
                    else
                        ok &= lod.positions.empty() && lod.basis.empty() &&
                              lod.indices.values.empty() && !lod.sections.empty() &&
                              !lod.issues.empty();
                    if (!lod.available())
                        ++unavailable;
                    if (lod.available())
                        for (auto& issue : lod.issues)
                            std::cerr << name << " " << key << " " << issue << '\n';
                }
            }
            std::cout << "mesh " << name << " " << placed << " " << instances << " " << hism << " "
                      << custom << " " << paint << " " << missing_mesh << " " << stats.requested
                      << " " << stats.partial << " " << stats.failed << " " << stats.lods << " "
                      << unavailable << " " << wide << " " << stats.sections << " "
                      << stats.vertices << " " << stats.triangles << " " << mesh_ms << " "
                      << (stats.allocated_bytes >> 20) << " " << memory << " " << rss("VmHWM:")
                      << std::endl;
            int nulls = 0, others = 0, models = 0, missing = 0;
            int streams = 0, actors = 0, components = 0, links = 0, deep = 0, sockets = 0,
                absolute = 0, moved = 0, issues = 0, cross = 0, nested = 0;
            std::unordered_set<std::string> unique;
            for (const auto& level : scene->levels) {
                unique.insert(level.world.path);
                seen.insert(folded(level.world.path));
                const auto& stats = level.coverage;
                nulls += stats.null_actors;
                others += stats.non_components;
                if (stats.actor_slots != int(level.actors.size()) + stats.null_actors ||
                    stats.duplicate_actors || stats.null_streams ||
                    stats.stream_slots != int(level.streams.size())) {
                    std::cerr << "Unexpected skipped slots in " << level.world.path << '\n';
                    ok = false;
                }
                for (auto& message : level.issues) {
                    if (!message.contains("Skeletal socket or bone"))
                        ok = false;
                    std::cerr << message << '\n';
                }
                issues += level.issues.size();
                actors += level.actors.size();
                components += level.components.size();
                streams += level.streams.size();
                if (&level != &scene->levels.front())
                    nested += level.streams.size();
                for (auto& stream : level.streams) {
                    if (!stream.level) {
                        ok = false;
                        continue;
                    }
                    auto& dest = scene->levels.at(*stream.level);
                    if (folded(dest.world.path) != folded(stream.world) ||
                        dest.placement != stream.world_transform)
                        ok = false;
                    cross += dest.world.container != level.world.container;
                    moved += stream.relative != Transform{};
                }
                std::unordered_map<int, const Component*> by_id;
                std::unordered_set<int> owners;
                for (auto& a : level.actors)
                    owners.insert(a.identity.export_index);
                for (auto& c : level.components)
                    by_id.emplace(c.identity.export_index, &c);
                if (owners.size() != level.actors.size() || by_id.size() != level.components.size())
                    ok = false;
                for (auto& a : level.actors)
                    if (a.root_export &&
                        by_id.at(*a.root_export)->actor_export != a.identity.export_index)
                        throw std::runtime_error("Wrong root owner " + a.identity.path);
                for (auto& c : level.components) {
                    if (c.actor_export && !owners.contains(*c.actor_export))
                        ok = false;
                    models += !c.actor_export;
                    missing += c.relative.has_value() && !c.world.has_value();
                    links += c.parent_export.has_value();
                    sockets += !c.socket.empty();
                    absolute += c.absolute_location || c.absolute_scale || c.absolute_rotation;
                    if (!c.socket.empty() && c.world)
                        ok = false;
                    if (c.relative && c.world) {
                        if ((c.absolute_location &&
                             c.relative->translation != c.world->translation) ||
                            (c.absolute_rotation && c.relative->rotation != c.world->rotation) ||
                            (c.absolute_scale && c.relative->scale != c.world->scale))
                            throw std::runtime_error("Absolute channel changed " + c.identity.path);
                    }
                    int depth = 0;
                    auto node = &c;
                    while (node->parent_export) {
                        if (++depth > int(by_id.size()))
                            throw std::runtime_error("Cycle " + c.identity.path);
                        node = by_id.at(*node->parent_export);
                    }
                    deep = std::max(deep, depth);
                }
            }
            ok &= issues == sockets && missing == sockets && moved == 0;
            if (name == "Triad") {
                int caches = 0;
                for (const auto& level : scene->levels)
                    for (const auto& actor : level.actors)
                        if (actor.identity.class_name == "EngageDistanceCache_BotTrainingMatch_C") {
                            ++caches;
                            ok &= actor.root_export == 6;
                        }
                ok &= caches == 2;
            }
            if (name == "HURM_Helix")
                ok &= custom == 39;
            if (name == "NPEV2")
                ok &= wide == 1;
            if (name == "Rook")
                ok &= placed == 9633 && paint == 1111 && stats.requested == 1215;
            if (name == "Bonsai")
                ok &= placed == 10998 && paint == 353 && stats.requested == 1256;
            if (name == "Plummet")
                ok &= placed == 10049 && hism == 1126 && stats.requested == 1375;
            if (name == "Rook")
                ok &= models == 6 && deep == 4 && cross == 1;
            if (name == "Bonsai")
                ok &= models == 5 && cross == 1;
            if (name == "Plummet")
                ok &= components == 10866 && cross == 1;
            if (name == "Infinity")
                ok &= nested == 1 && unique.size() == 41 && scene->levels.size() == 42;
            if (name == "NPEV2")
                ok &= nested == 13 && unique.size() == 53 && scene->levels.size() == 66 &&
                      sockets == 3 && absolute == 3;
            if (name == "Range" || name == "RangeV2")
                ok &= sockets == 1 && deep == 4;
            if (name == "Port")
                ok &= absolute == 16;
            std::cout << name << " " << unique.size() << " " << scene->levels.size() << " "
                      << streams << " " << actors << " " << components << " " << links << " "
                      << deep << " " << sockets << " " << absolute << " " << moved << " " << nested
                      << " " << cross << " " << issues << " " << nulls << " " << others << " "
                      << models << " " << std::round(ms.count() * 10) / 10 << " " << memory
                      << std::endl;
        };
        // Start with entry worlds, then exercise every uncovered file independently.
        for (auto& map : maps) {
            auto stem = map.substr(map.rfind('.') + 1);
            auto parent = std::filesystem::path(map).parent_path().filename().string();
            if ((folded(stem) == folded(parent) && stem != "AuxiliaryZones") ||
                (stem.starts_with("Skirmish_") && stem.size() == 10) || stem == "Range" ||
                stem == "RangeV2" || stem == "MainMenuV2" ||
                stem == "CharacterSelectPersistentLevel")
                run(map);
        }
        for (auto& map : maps)
            if (!seen.contains(folded(map)))
                run(map);
        for (auto& [format, total] : formats)
            std::cout << "format " << format << " " << total << "\n";
        ok &= inherited_meshes == 21684 && inherited_overrides == 15682 && clusters == 34057 &&
              culls == 18 && visibility == 20464;
        std::cout << "inherited meshes " << inherited_meshes << " override arrays "
                  << inherited_overrides << " cluster nodes " << clusters << " cull settings "
                  << culls << " visibility settings " << visibility << '\n';
        std::cout << "covered " << seen.size() << " of " << maps.size() << " RSS after release "
                  << rss() << '\n';
        ok &= maps.size() == 927 &&
              std::ranges::all_of(maps, [&](auto& map) { return seen.contains(folded(map)); });
    }
    return ok;
}

bool check_cook(const Inputs& inputs) {
    auto invalid = inputs;
    invalid.mappings = __FILE__;
    if (!rejected(invalid, "usmap"))
        return false;
    invalid = inputs;
    invalid.containers = std::filesystem::path(__FILE__).parent_path();
    if (!rejected(invalid, "global.utoc"))
        return false;

    const auto first = scan(inputs);
#if defined(__linux__)
    // Check before reopening or giving the GC a chance to finalize leaked TOC handles.
    const auto directory = std::filesystem::canonical(inputs.containers);
    for (const auto& fd : std::filesystem::directory_iterator("/proc/self/fd")) {
        std::error_code ec;
        const auto target = std::filesystem::read_symlink(fd, ec);
        if (!ec && target.parent_path() == directory) {
            std::cerr << "Container still open after session close: " << target << '\n';
            return false;
        }
    }
#endif
    const auto second = scan(inputs);
    std::size_t ascent = std::ranges::count_if(first.maps, [](const auto& path) {
        return path.starts_with("ShooterGame/Content/Maps/Ascent/");
    });
    std::cout << first.containers.size() << " containers, " << first.package_count << " packages, "
              << first.maps.size() << " maps, " << ascent << " Ascent\n";
    if (first.containers.size() != 28 || first.package_count != 293241 ||
        first.maps.size() != 925 || ascent != 43 ||
        !std::ranges::binary_search(first.maps, "ShooterGame/Content/Maps/Ascent/Ascent.umap") ||
        first.maps != second.maps || first.containers.size() != second.containers.size())
        return false;

    bool basalt = false;
    for (size_t i = 0; i < first.containers.size(); ++i) {
        const auto& a = first.containers[i];
        const auto& b = second.containers[i];
        if (!std::ranges::is_sorted(a.packages, {}, &Package::path) || a.name != b.name ||
            !std::ranges::equal(a.packages, b.packages, [](const Package& x, const Package& y) {
                return x.path == y.path && x.id == y.id;
            }))
            return false;
        if (a.name == "pakchunk1-WindowsClient.utoc") {
            basalt = std::ranges::any_of(a.packages, [](const Package& p) {
                return p.id == 0x3CB6FDEF58052509ULL &&
                       p.path == "ShooterGame/Content/Environment/Infinity/WorldMaterials/Rock/M1/"
                                 "Rock_M1_BasaltB_Blend_MI.uasset";
            });
        }
    }
    if (!basalt)
        std::cerr << "Missing BasaltB package identity\n";
    return basalt;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2)
        return 1;
    if (std::string_view(argv[1]) == "inputs")
        return check_inputs() ? 0 : 1;
    Inputs inputs{setting("UNWEAVE_CONTAINERS"), setting("UNWEAVE_KEY"),
                  setting("UNWEAVE_MAPPINGS"), setting("UNWEAVE_OODLE"), setting("UNWEAVE_ZLIB")};
    if (inputs.containers.empty())
        return 77;
    if (std::string_view(argv[1]) == "run") {
        unweave::Request request{
            inputs, unweave::world_path("ShooterGame/Content/Maps/Ascent/Ascent.umap")};
        std::stop_source stop;
        auto interrupted = unweave::run(request, stop.get_token(), [&](auto& p) {
            if (p.levels == 2)
                stop.request_stop();
        });
        if (interrupted.progress.status != unweave::Status::cancelled || interrupted.error ||
            interrupted.progress.levels != 2)
            return 1;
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
        if (!art || !fog || !sky || p.registries != 41 || p.lit_lods != 5036 ||
            p.unsupported_fields)
            return 1;
        if (result.error || p.levels != 44 || p.actors != 7099 || p.components != 9621 ||
            p.traversal <= 0 || p.opening <= 0 || p.geometry <= 0 || p.placements != 9983 ||
            p.instances != 6136 || p.materials != 771 || p.resources != 1848 || p.failed_assets ||
            p.meshes.bodies != 1237 || p.meshes.boxes != 55 || p.meshes.capsules != 2 ||
            p.meshes.convex != 544 || p.meshes.convex_vertices != 12327 ||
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
                        .identity.path.ends_with(
                            ".AScaffold_3_ConcreteWallB_5.InstancedStaticMesh"))
                    overrides += mesh.material_for(m, lod.sections.at(0))
                                     .target.value()
                                     .path.contains("StoneBrickWall_B_M0_MI");
            }
        std::cout << "Ascent paint " << painted << " overrides " << overrides << " roof " << roof
                  << " tree " << tree << '\n';
        if (!roof || !tree || !foundation || painted != 593 || overrides != 1)
            return 1;
        request.world = "/Game/Missing.Missing";
        auto failure = unweave::run(request);
        return failure.progress.status == unweave::Status::failed &&
                       failure.error->message.contains(request.world)
                   ? 0
                   : 1;
    }
    if (std::string_view(argv[1]) == "meshes")
        return check_meshes(inputs) ? 0 : 1;
    if (std::string_view(argv[1]) == "scene")
        return check_scene(inputs) ? 0 : 1;
    if (std::string_view(argv[1]) == "cohort")
        return cohort(inputs) ? 0 : 1;
    return check_cook(inputs) ? 0 : 1;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
