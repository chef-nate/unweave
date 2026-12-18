#pragma once
#include <unweave/asset.hpp>
namespace unweave {
struct Request {
    asset::Inputs inputs;
    std::string world; // Empty selects discovery.
};
std::expected<Request, std::string> arguments(int argc, char** argv);
std::string world_path(std::string map);

enum class Status { running, complete, partial, cancelled, failed };
struct Progress {
    Status status = Status::running;
    std::string phase;
    void tick(double seconds);
    double elapsed{}, opening{}, discovery{}, traversal{};
    size_t containers{}, packages{}, maps{}, levels{}, actors{}, components{}, placements{},
        instances{}, unassigned{}, warnings{};
};
struct Run {
    Progress progress;
    asset::Inventory inventory;
    asset::Scene scene;
    std::optional<asset::Error> error;
};
Run run(const Request&, std::stop_token stop = {},
        const std::function<void(const Progress&)>& publish = {});
} // namespace unweave
