#pragma once
#include <array>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unweave/asset.hpp>
#include <vector>
#ifdef UNWEAVE_WITH_SHADER
#include <unweave/analysis.hpp>
#endif
namespace unweave {
inline constexpr char usage[] =
    "[--workers N] [--retain] [--until extract|shader] [--map WORLD | --all-maps | "
    "--shader HASH | --audit-sm6 | --texture EXPORT [--mip N]] [CONTAINERS KEY_FILE USMAP OODLE "
    "[ZLIB]]\n"
    "Maps default to shader analysis when built, otherwise extraction. No workload selects "
    "discovery.\n";
#ifdef UNWEAVE_WITH_SHADER
inline constexpr bool shader_available = true;
#else
inline constexpr bool shader_available = false;
#endif
enum class WorldKind { primary, sublevel, auxiliary };
WorldKind classify_world(std::string_view package);
std::vector<std::string> worlds(const asset::Inventory&);
enum class Endpoint { automatic, extract, shader };
enum class ShaderScope { none, materials, member, audit };
struct Request {
    asset::Inputs inputs;
    std::string world;
    std::string texture;
    std::optional<size_t> mip;
    int workers{}; // Zero selects the endpoint default.
    Endpoint until{};
    bool all_maps{}, audit{};
    std::string member;
    bool retain{};
    bool discovery() const {
        return world.empty() && texture.empty() && member.empty() && !audit && !all_maps;
    }
};
struct Plan {
    ShaderScope scope;
    int workers;
};
std::expected<Plan, std::string> resolve(const Request&);
std::expected<Request, std::string> arguments(int argc, char** argv, bool dashboard = false);
std::string world_path(std::string map);

enum class Status { running, complete, partial, cancelled, failed };
enum class Phase {
    open,
    discover,
    levels,
    meshes,
    texture,
    decode,
    materials,
    textures,
    shaders,
    analysis
};
inline constexpr std::array phase_names{"Open",        "Discover", "Levels",    "Meshes",
                                        "Texture",     "Decode",   "Materials", "Textures",
                                        "Shader data", "Analysis"};
struct Progress {
    Status status = Status::running;
    Phase phase = Phase::open;
    const char* phase_name() const { return phase_names[int(phase)]; }
    void tick(double seconds);
    int workers = 1;
    size_t item{}, total{};
    std::string world;
    asset::MeshProgress meshes;
    ShaderScope scope{};
#ifdef UNWEAVE_WITH_SHADER
    ShaderProgress analysis;
#endif
    double elapsed{}, opening{}, discovery{}, traversal{}, geometry{}, texture_read{}, decoding{},
        material_read{}, texture_metadata{}, shader_read{};
    size_t archives{}, shader_maps{}, outputs{}, groups{}, psos{}, matched_resources{};
    size_t materials{}, resources{}, parameters{}, textures{}, mips{}, failed_assets{},
        registries{}, builds{}, lit_lods{}, environment{}, unsupported_fields{};
    size_t errors() const {
        size_t n = meshes.failed + failed_assets + (status == Status::failed);
#ifdef UNWEAVE_WITH_SHADER
        n += analysis.failed_entries + analysis.malformed;
#endif
        return n;
    }
    size_t containers{}, packages{}, maps{}, levels{}, actors{}, components{}, placements{},
        instances{}, unassigned{}, warnings{};
};
struct Run {
    Progress progress;
    struct Item {
        Progress progress;
        std::optional<asset::Error> error;
    };
    std::vector<Item> items;
    asset::Inventory inventory;
#ifdef UNWEAVE_WITH_SHADER
    ShaderResults analysis;
#endif
    asset::Scene scene;
    asset::Geometry geometry;
    asset::Materials materials;
    std::shared_ptr<const asset::ShaderCatalog> shaders;
    std::unordered_map<std::string, std::expected<asset::Texture, asset::Error>> textures;
    std::optional<asset::Texture> texture;
    std::optional<asset::Image> image;
    struct Diagnostic {
        Phase phase;
        std::string message;
        bool error = false;
        std::string cause;
    };
    std::vector<Diagnostic> diagnostics;
    std::optional<asset::Error> error;
};
// Bulk runs deliver each complete or partial map synchronously before releasing it.
using OnMap = std::function<void(const Run&)>;
Run run(const Request&, std::stop_token stop = {},
        const std::function<void(const Progress&)>& publish = {}, const OnMap& on_map = {});
// Reuse the supplied mount in place of opening Request::inputs.
Run run(asset::Session&, const Request&, std::stop_token stop = {},
        const std::function<void(const Progress&)>& publish = {}, const OnMap& on_map = {});
} // namespace unweave
