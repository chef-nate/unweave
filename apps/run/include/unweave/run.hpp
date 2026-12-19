#pragma once
#include <unweave/asset.hpp>
#ifdef UNWEAVE_WITH_SHADER
#include <unweave/analysis.hpp>
#endif
namespace unweave {
enum class ShaderScope { none, materials, member, audit };
struct Request {
    asset::Inputs inputs;
    std::string world;
    std::string texture;
    std::optional<size_t> mip;
    int workers = 1;
    ShaderScope scope{};
    std::string member;
    bool retain{};
};
std::expected<Request, std::string> arguments(int argc, char** argv);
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
    size_t containers{}, packages{}, maps{}, levels{}, actors{}, components{}, placements{},
        instances{}, unassigned{}, warnings{};
};
struct Run {
    Progress progress;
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
Run run(const Request&, std::stop_token stop = {},
        const std::function<void(const Progress&)>& publish = {});
// Reuse a mounted provider for successive map selections.
Run run_map(asset::Session&, std::string world, std::stop_token stop = {}, int workers = 1);
} // namespace unweave
