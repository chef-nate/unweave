#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <unweave/asset.hpp>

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
           attachments == 1481 && scaffold && decal && shared;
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
    if (std::string_view(argv[1]) == "scene")
        return check_scene(inputs) ? 0 : 1;
    return check_cook(inputs) ? 0 : 1;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
