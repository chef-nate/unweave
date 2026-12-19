#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <format>
#include <unordered_set>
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
    if (argc >= 2 && std::string_view(argv[1]) == "--workers") {
        if (argc < 3)
            return std::unexpected("Missing worker count");
        std::string_view value = argv[2];
        auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), r.workers);
        if (ec != std::errc{} || end != value.data() + value.size() || r.workers < 1 ||
            r.workers > asset::mesh_batch_size)
            return std::unexpected(std::format("Expected 1 to {} workers", asset::mesh_batch_size));
        argv += 2;
        argc -= 2;
    }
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
        return std::unexpected(
            "Expected [--workers N] [--map WORLD | --texture EXPORT [--mip N]] [CONTAINERS "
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
    else if (phase == Phase::materials)
        material_read = elapsed - opening - traversal - geometry;
    else if (phase == Phase::shaders)
        shader_read = elapsed - opening - traversal - geometry - material_read - texture_metadata;
    else if (phase == Phase::textures)
        texture_metadata = elapsed - opening - traversal - geometry - material_read;
    else if (phase == Phase::meshes)
        geometry = elapsed - opening - traversal;
    else
        traversal = elapsed - opening;
}
static Run execute_request(asset::Session* session, const Request& request, std::stop_token stop,
                           const std::function<void(const Progress&)>& publish) {
    using Clock = std::chrono::steady_clock;
    Run out;
    auto& p = out.progress;
    p.workers = std::clamp(request.workers, 1, asset::mesh_batch_size);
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
        std::unique_ptr<asset::Session> owned;
        if (!session) {
            auto opened = asset::Session::open(request.inputs);
            if (!opened) {
                out.error = opened.error();
                return;
            }
            owned = std::move(*opened);
            session = owned.get();
        }
        update();
        if (stop.stop_requested())
            return;
        if (!request.texture.empty()) {
            p.phase = Phase::texture;
            update();
            auto texture = session->read_texture(request.texture, request.mip);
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
            auto inventory = session->discover();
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
        auto scene = session->read_scene(request.world, asset::Scope::referenced, stop,
                                         [&](const asset::Level& l) {
                                             ++p.levels;
                                             p.registries += l.registry.target.has_value();
                                             p.builds += l.builds.size();
                                             p.environment += l.environment.size();
                                             for (auto& [_, fields] : l.environment)
                                                 for (auto& f : fields)
                                                     p.unsupported_fields += !f.unsupported.empty();
                                             for (auto& mesh : l.meshes)
                                                 for (auto& lod : mesh.lods)
                                                     p.lit_lods += l.builds.contains(lod.build_id);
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
        auto warn = [&](std::string message, std::string cause = {}) {
            out.diagnostics.push_back({p.phase, std::move(message), false, std::move(cause)});
            ++p.warnings;
        };
        for (auto& l : out.scene.levels) {
            for (auto& [id, fields] : l.environment)
                for (auto& f : fields)
                    if (!f.unsupported.empty())
                        warn(std::format("Unsupported {} field {} · {} export {}", f.unsupported,
                                         f.name, l.world.path, id));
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
        out.geometry = session->read_meshes(
            out.scene, stop,
            [&](auto& stats) {
                p.meshes = stats;
                update();
            },
            p.workers);
        for (auto& [path, mesh] : out.geometry) {
            if (!mesh) {
                out.diagnostics.push_back({p.phase, mesh.error().message, true});
                continue;
            }
            for (auto& issue : mesh->issues)
                warn(issue + " · " + path, issue);
            for (size_t i = 0; i < mesh->lods.size(); ++i)
                for (auto& issue : mesh->lods[i].issues)
                    warn(std::format("LOD {} {} · {} ({})", i, issue,
                                     path.substr(path.rfind('.') + 1), path),
                         issue);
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

        if (stop.stop_requested())
            return;
        update();
        p.phase = Phase::materials;
        update();
        auto failure = [&](const asset::Error& e) {
            out.diagnostics.push_back({p.phase, e.message, true});
            ++p.failed_assets;
        };
        auto follow = [&](const asset::ObjectLink& root) {
            auto* link = &root;
            std::vector<std::string_view> chain;
            while (link->target && !stop.stop_requested()) {
                auto& id = *link->target;
                auto& path = id.path;
                if (std::ranges::find(chain, path) != chain.end()) {
                    warn("Material parent cycle · " + path);
                    return;
                }
                if (out.materials.contains(path))
                    return;
                chain.push_back(path);
                auto& m = out.materials.emplace(path, session->read_material(path)).first->second;
                if (m && (m->identity.export_index != id.export_index ||
                          m->identity.container != id.container))
                    m = std::unexpected(
                        asset::Error{asset::Stage::reading, "Material origin changed · " + path});
                if (!m) {
                    failure(m.error());
                    return;
                }
                ++p.materials;
                p.resources += m->resources.size();
                p.parameters += m->parameters.size() + m->defaults.size();
                for (auto& issue : m->issues)
                    warn(issue + " · " + path, issue);
                if (p.materials % 16 == 0)
                    update();
                link = &m->parent;
                if (m->instance && !link->target)
                    warn("Missing parent · " + path);
            }
        };
        for (auto& [_, mesh] : out.geometry)
            if (mesh)
                for (auto& slot : mesh->materials)
                    follow(slot.material);
        for (auto& level : out.scene.levels)
            for (auto& mesh : level.meshes)
                for (auto& link : mesh.overrides)
                    follow(link);
        if (stop.stop_requested())
            return;
        update();
        p.phase = Phase::textures;
        update();
        auto inspect = [&](const asset::ObjectLink& link) {
            if (!link.target || stop.stop_requested())
                return;
            auto& id = *link.target;
            if (out.textures.contains(id.path))
                return;
            auto& t = out.textures.emplace(id.path, session->read_texture(id.path)).first->second;
            if (t && (t->identity.export_index != id.export_index ||
                      t->identity.container != id.container))
                t = std::unexpected(
                    asset::Error{asset::Stage::reading, "Texture origin changed · " + id.path});
            if (!t) {
                failure(t.error());
                return;
            }
            ++p.textures;
            p.mips += t->mips.size();
            if (t->virtual_texture || t->mips.empty())
                warn("No ordinary mip surface · " + id.path,
                     t->virtual_texture ? "Virtual texture" : "No ordinary mip data");
            if (p.textures % 32 == 0)
                update();
        };
        for (auto& [path, m] : out.materials)
            if (m) {
                for (auto& param : m->parameters)
                    if (param.kind == asset::ParameterKind::texture)
                        inspect(param.texture);
                if (m->references)
                    for (auto& ref : *m->references)
                        inspect(ref);
            }
        if (stop.stop_requested())
            return;
        update();
        p.phase = Phase::shaders;
        update();
        auto catalog = session->shader_catalog(stop);
        if (!catalog) {
            out.error = catalog.error();
            return;
        }
        out.shaders = std::move(*catalog);
        for (auto& issue : out.shaders->issues)
            warn(issue);
        p.archives = out.shaders->archives.size();
        std::unordered_set<std::string_view> sm5, sm6;
        for (auto& a : out.shaders->archives) {
            p.shader_maps += a.maps.size();
            p.outputs += a.shaders.size();
            p.groups += a.groups.size();
            if (!a.path.contains("PCD3D_SM6") && !a.path.contains("PCD3D_SM5"))
                continue;
            auto& hashes = a.path.contains("PCD3D_SM6") ? sm6 : sm5;
            for (auto& m : a.maps)
                hashes.insert(m.hash);
        }
        for (auto& pipeline : out.shaders->pipelines)
            p.psos += pipeline.states.size();
        for (auto& [path, m] : out.materials)
            if (m)
                for (auto& resource : m->resources)
                    if (resource) {
                        auto& r = *resource;
                        if ((r.platform == "SP_PCD3D_SM6" && sm6.contains(r.hash)) ||
                            (r.platform == "SP_PCD3D_SM5" && sm5.contains(r.hash)))
                            ++p.matched_resources;
                        else
                            warn("Missing shader archive membership " + r.hash + " · " + path);
                    }
    };
    execute();
    if (stop.stop_requested()) {
        p.status = Status::cancelled;
        out.error.reset();
    } else
        p.status = out.error                                            ? Status::failed
                   : (p.warnings || p.meshes.failed || p.failed_assets) ? Status::partial
                                                                        : Status::complete;
    update();
    return out;
}
Run run(const Request& request, std::stop_token stop,
        const std::function<void(const Progress&)>& publish) {
    return execute_request(nullptr, request, stop, publish);
}
Run run_map(asset::Session& session, std::string world, std::stop_token stop, int workers) {
    return execute_request(&session, Request{.world = std::move(world), .workers = workers}, stop,
                           {});
}
} // namespace unweave
