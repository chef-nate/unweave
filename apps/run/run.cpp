#include <charconv>
#include <cstdlib>
#include <format>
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
    } else if (argc >= 3 && std::string_view(argv[1]) == "--texture") {
        r.texture = argv[2];
        if (r.texture.empty())
            return std::unexpected("Empty texture path");
        argc -= 2;
        argv += 2;
        if (argc >= 3 && std::string_view(argv[1]) == "--mip") {
            std::string_view value = argv[2];
            size_t mip{};
            auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), mip);
            if (ec != std::errc{} || end != value.data() + value.size())
                return std::unexpected("Invalid mip ordinal");
            r.mip = mip;
            argc -= 2;
            argv += 2;
        }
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
        return std::unexpected("Expected [--map WORLD | --texture EXPORT [--mip N]] [CONTAINERS "
                               "KEY_FILE USMAP OODLE [ZLIB]]");
    if (r.inputs.containers.empty() || r.inputs.key.empty() || r.inputs.mappings.empty() ||
        r.inputs.oodle.empty())
        return std::unexpected("Set UNWEAVE_CONTAINERS, UNWEAVE_KEY, UNWEAVE_MAPPINGS and "
                               "UNWEAVE_OODLE or supply positional paths");
    return r;
}
void Progress::tick(double seconds) {
    elapsed = seconds;
    if (phase == Phase::open)
        opening = elapsed;
    else if (phase == Phase::discover)
        discovery = elapsed - opening;
    else if (phase == Phase::texture)
        texture_read = elapsed - opening;
    else if (phase == Phase::decode)
        decoding = elapsed - opening - texture_read;
    else if (phase == Phase::meshes)
        geometry = elapsed - opening - traversal;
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
    auto execute = [&] {
        update();
        if (stop.stop_requested())
            return;
        auto session = asset::Session::open(request.inputs);
        update();
        if (!session) {
            out.error = session.error();
            return;
        }
        if (stop.stop_requested())
            return;
        if (!request.texture.empty()) {
            p.phase = Phase::texture;
            update();
            auto texture = (*session)->read_texture(request.texture, request.mip);
            if (!texture) {
                out.error = texture.error();
                return;
            }
            out.texture = std::move(*texture);
            update();
            if (request.mip && !stop.stop_requested()) {
                p.phase = Phase::decode;
                update();
                auto image = asset::decode(*out.texture);
                if (!image)
                    out.error = image.error();
                else
                    out.image = std::move(*image);
            } else if (out.texture->virtual_texture || out.texture->mips.empty()) {
                ++p.warnings;
                out.diagnostics.push_back({p.phase, "Virtual texture or no ordinary mip data"});
            }
            return;
        }
        if (request.world.empty()) {
            p.phase = Phase::discover;
            update();
            auto inventory = (*session)->discover();
            if (!inventory) {
                out.error = inventory.error();
                return;
            }
            out.inventory = std::move(*inventory);
            p.containers = out.inventory.containers.size();
            p.packages = out.inventory.package_count;
            p.maps = out.inventory.maps.size();
            return;
        }
        p.phase = Phase::levels;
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
                                                }
                                                update();
                                            });
        if (!scene) {
            out.error = scene.error();
            return;
        }
        out.scene = std::move(*scene);
        auto warn = [&](std::string message) {
            out.diagnostics.push_back({p.phase, std::move(message)});
            ++p.warnings;
        };
        for (auto& l : out.scene.levels) {
            for (auto& issue : l.issues)
                warn(issue + " · " + l.world.path);
            for (auto& m : l.meshes)
                for (auto& issue : m.issues)
                    warn(issue + " · " + l.components[m.component].identity.path);
        }
        update();
        if (stop.stop_requested())
            return;
        p.phase = Phase::meshes;
        out.geometry = (*session)->read_meshes(out.scene, stop, [&](auto& stats) {
            p.meshes = stats;
            update();
        });
        for (auto& [path, mesh] : out.geometry) {
            if (!mesh) {
                out.diagnostics.push_back({p.phase, mesh.error().message, true});
                continue;
            }
            for (auto& issue : mesh->issues)
                warn(issue + " · " + path);
            for (size_t i = 0; i < mesh->lods.size(); ++i)
                for (auto& issue : mesh->lods[i].issues)
                    warn(std::format("LOD {} {} · {} ({})", i, issue,
                                     path.substr(path.rfind('.') + 1), path));
        }
        for (auto& l : out.scene.levels)
            for (auto& m : l.meshes) {
                if (!m.mesh.target)
                    continue;
                auto it = out.geometry.find(m.mesh.target->path);
                if (it == out.geometry.end() || !it->second)
                    continue;
                auto& lods = it->second->lods;
                for (size_t i = 0; i < m.lods.size(); ++i) {
                    if (m.lods[i].override_colors.empty())
                        continue;
                    if (i >= lods.size() ||
                        (lods[i].available() && !lods[i].accepts_paint(m.lods[i])))
                        warn(std::format("LOD {} incompatible paint · {}", i,
                                         l.components[m.component].identity.path));
                }
            }
    };
    execute();
    if (stop.stop_requested()) {
        p.status = Status::cancelled;
        out.error.reset();
    } else
        p.status = out.error                         ? Status::failed
                   : (p.warnings || p.meshes.failed) ? Status::partial
                                                     : Status::complete;
    update();
    return out;
}
} // namespace unweave
