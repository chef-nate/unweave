#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>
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

Inventory scan(const Inputs& inputs) {
    auto session = Session::open(inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    auto result = (*session)->discover();
    if (!result)
        throw std::runtime_error(result.error().message);
    return std::move(*result);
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
    return check_cook(inputs) ? 0 : 1;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
