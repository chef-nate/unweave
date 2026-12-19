#pragma once
#include <unweave/asset.hpp>
namespace unweave {
struct Request {
    asset::Inputs inputs;
    std::string world;
    std::string texture;
    std::optional<size_t> mip;
};
std::expected<Request, std::string> arguments(int argc, char** argv);
std::string world_path(std::string map);

enum class Status { running, complete, partial, cancelled, failed };
enum class Phase { open, discover, levels, meshes, texture, decode };
inline constexpr std::array phase_names{"Open",   "Discover", "Levels",
                                        "Meshes", "Texture",  "Decode"};
struct Progress {
    Status status = Status::running;
    Phase phase = Phase::open;
    const char* phase_name() const { return phase_names[int(phase)]; }
    void tick(double seconds);
    asset::MeshProgress meshes;
    double elapsed{}, opening{}, discovery{}, traversal{}, geometry{}, texture_read{}, decoding{};
    size_t containers{}, packages{}, maps{}, levels{}, actors{}, components{}, placements{},
        instances{}, unassigned{}, warnings{};
};
struct Run {
    Progress progress;
    asset::Inventory inventory;
    asset::Scene scene;
    asset::Geometry geometry;
    std::optional<asset::Texture> texture;
    std::optional<asset::Image> image;
    struct Diagnostic {
        Phase phase;
        std::string message;
        bool error = false;
    };
    std::vector<Diagnostic> diagnostics;
    std::optional<asset::Error> error;
};
Run run(const Request&, std::stop_token stop = {},
        const std::function<void(const Progress&)>& publish = {});
} // namespace unweave
