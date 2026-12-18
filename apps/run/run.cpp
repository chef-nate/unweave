#include <cstdlib>
#include <unweave/run.hpp>
namespace unweave {
std::string world_path(std::string map) {
    constexpr std::string_view prefix = "ShooterGame/Content/";
    if (map.starts_with(prefix))
        map.replace(0, prefix.size(), "/Game/");
    if (map.ends_with(".umap"))
        map.resize(map.size() - 5);
    if (!map.empty() && map.find('.') == map.npos)
        map += "." + map.substr(map.rfind('/') + 1);
    return map;
}
std::expected<Request, std::string> arguments(int argc, char** argv) {
    Request r;
    if (argc >= 3 && std::string_view(argv[1]) == "--map") {
        r.world = world_path(argv[2]);
        if (r.world.empty())
            return std::unexpected("Empty map");
        argv += 2;
        argc -= 2;
    }
    auto env = [](const char* name) {
        auto s = std::getenv(name);
        return s ? s : "";
    };
    if (argc == 1)
        r.inputs = {env("UNWEAVE_CONTAINERS"), env("UNWEAVE_KEY"), env("UNWEAVE_MAPPINGS"),
                    env("UNWEAVE_OODLE"), env("UNWEAVE_ZLIB")};
    else if (argc == 5 || argc == 6)
        r.inputs = {argv[1], argv[2], argv[3], argv[4], argc == 6 ? argv[5] : ""};
    else
        return std::unexpected("Expected [--map WORLD] [CONTAINERS KEY_FILE USMAP OODLE [ZLIB]]");
    if (r.inputs.containers.empty() || r.inputs.key.empty() || r.inputs.mappings.empty() ||
        r.inputs.oodle.empty())
        return std::unexpected("Set UNWEAVE_CONTAINERS, UNWEAVE_KEY, UNWEAVE_MAPPINGS and "
                               "UNWEAVE_OODLE or supply positional paths");
    return r;
}
void Progress::tick(double seconds) {
    elapsed = seconds;
    if (phase == "Open")
        opening = elapsed;
    else if (phase == "Discover")
        discovery = elapsed - opening;
    else
        traversal = elapsed - opening;
}
Run run(const Request& request, std::stop_token stop,
        const std::function<void(const Progress&)>& publish) {
    using Clock = std::chrono::steady_clock;
    Run out;
    auto& p = out.progress;
    auto start = Clock::now();
    auto update = [&] {
        p.tick(std::chrono::duration<double>(Clock::now() - start).count());
        if (publish)
            publish(p);
    };
    p.phase = "Open";
    update();
    if (!stop.stop_requested()) {
        auto session = asset::Session::open(request.inputs);
        update();
        if (!session)
            out.error = session.error();
        else if (!stop.stop_requested()) {
            if (request.world.empty()) {
                p.phase = "Discover";
                update();
                auto inventory = (*session)->discover();
                if (!inventory)
                    out.error = inventory.error();
                else {
                    out.inventory = std::move(*inventory);
                    p.containers = out.inventory.containers.size();
                    p.packages = out.inventory.package_count;
                    p.maps = out.inventory.maps.size();
                }
            } else {
                p.phase = "Levels";
                update();
                auto scene = (*session)->read_scene(request.world, asset::Scope::referenced, stop,
                                                    [&](const asset::Level& l) {
                                                        ++p.levels;
                                                        p.actors += l.actors.size();
                                                        p.components += l.components.size();
                                                        for (auto& m : l.meshes) {
                                                            p.placements += m.placement_count();
                                                            p.instances += m.instances.size();
                                                            p.unassigned += !m.mesh.package_index;
                                                            p.warnings += m.issues.size();
                                                        }
                                                        update();
                                                    });
                if (!scene)
                    out.error = scene.error();
                else {
                    out.scene = std::move(*scene);
                    for (auto& l : out.scene.levels)
                        p.warnings += l.issues.size();
                }
            }
        }
    }
    if (stop.stop_requested()) {
        p.status = Status::cancelled;
        out.error.reset();
    } else
        p.status = out.error ? Status::failed : p.warnings ? Status::partial : Status::complete;
    update();
    return out;
}
} // namespace unweave
