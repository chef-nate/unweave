#include "cook.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace unweave::asset;

namespace {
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

} // namespace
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

int check_application(const Inputs&);
bool check_scene(const Inputs&);
bool check_meshes(const Inputs&);
int main(int argc, char** argv) try {
    if (argc != 2)
        return 1;
    if (std::string_view(argv[1]) == "inputs")
        return check_inputs() ? 0 : 1;
    auto inputs = cook_inputs();
    if (!inputs)
        return 77;
    std::string_view mode = argv[1];
    if (mode == "run")
        return check_application(*inputs);
    if (mode == "meshes")
        return !check_meshes(*inputs);
    if (mode == "scene")
        return !check_scene(*inputs);
    return mode == "cook" && check_cook(*inputs) ? 0 : 1;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
