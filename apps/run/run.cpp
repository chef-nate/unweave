#include "analysis.hpp"
#include <algorithm>
#include <format>
#include <unweave/run.hpp>
namespace unweave {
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
#ifdef UNWEAVE_WITH_SHADER
    else if (phase == Phase::analysis)
        analysis.elapsed = elapsed - opening - traversal - geometry - material_read -
                           texture_metadata - shader_read;
#endif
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
                           const std::function<void(const Progress&)>& publish, const OnMap& on_map,
                           size_t item = 0, size_t total = 0) {
    using Clock = std::chrono::steady_clock;
    Run out;
    auto& p = out.progress;
    p.world = request.world;
    p.item = item;
    p.total = total;
    auto start = Clock::now();
    auto update = [&] {
        p.tick(std::chrono::duration<double>(Clock::now() - start).count());
        if (publish)
            publish(p);
    };
    auto execute = [&] {
        auto plan = resolve(request);
        if (!plan) {
            out.error = asset::Error{asset::Stage::reading, plan.error()};
            return;
        }
        p.workers = plan->workers;
        p.scope = plan->scope;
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
        auto warn = [&](std::string message, std::string cause = {}) {
            out.diagnostics.push_back({p.phase, std::move(message), false, std::move(cause)});
            ++p.warnings;
        };
        auto shaders = [&] {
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
            using Location = std::pair<size_t, size_t>;
            std::unordered_map<std::string_view, std::vector<Location>> sm5, sm6;
            for (auto& a : out.shaders->archives) {
                p.shader_maps += a.maps.size();
                p.outputs += a.shaders.size();
                p.groups += a.groups.size();
                if (out.materials.empty() ||
                    (!a.path.contains("PCD3D_SM6") && !a.path.contains("PCD3D_SM5")))
                    continue;
                auto& hashes = a.path.contains("PCD3D_SM6") ? sm6 : sm5;
                for (auto& m : a.maps)
                    hashes[m.hash].emplace_back(&a - out.shaders->archives.data(),
                                                &m - a.maps.data());
            }
            for (auto& pipeline : out.shaders->pipelines)
                p.psos += pipeline.states.size();
            for (auto& [path, m] : out.materials)
                if (m)
                    for (auto& resource : m->resources)
                        if (resource) {
                            auto& r = *resource;
                            auto& index = r.platform == "SP_PCD3D_SM6" ? sm6 : sm5;
                            auto rows = index.find(r.hash);
                            if ((r.platform != "SP_PCD3D_SM5" && r.platform != "SP_PCD3D_SM6") ||
                                rows == index.end()) {
                                warn("Missing shader archive membership " + r.hash + " · " + path);
                                continue;
                            }
                            ++p.matched_resources;
#ifdef UNWEAVE_WITH_SHADER
                            if (p.scope == ShaderScope::materials && r.platform == "SP_PCD3D_SM6")
                                for (auto [archive, map] : rows->second)
                                    out.analysis.maps.push_back(
                                        {path, size_t(&resource - m->resources.data()), archive,
                                         map});
#endif
                        }
#ifdef UNWEAVE_WITH_SHADER
            if (p.scope != ShaderScope::none && !stop.stop_requested()) {
                update();
                p.phase = Phase::analysis;
                update();
                analyse_entries(out, *session, request, stop, update);
            }
#endif
        };
        if (!request.all_maps &&
            (p.scope == ShaderScope::audit || p.scope == ShaderScope::member)) {
            shaders();
            return;
        }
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
            if (request.all_maps) {
                auto paths = worlds(out.inventory);
                std::erase_if(paths, [](const auto& path) {
                    return classify_world(path) != WorldKind::primary;
                });
                if (paths.empty()) {
                    out.error = asset::Error{asset::Stage::discovery, "No primary maps found"};
                    return;
                }
                p.total = paths.size();
                update();
                Request next = request;
                next.all_maps = false;
                for (auto& path : paths) {
                    if (stop.stop_requested())
                        break;
                    next.world = world_path(path);
                    auto result = execute_request(session, next, stop, publish, {},
                                                  out.items.size() + 1, p.total);
                    out.items.push_back({result.progress, result.error});
                    if (on_map)
                        on_map(result);
                }
            }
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
        shaders();
    };
    execute();
    if (stop.stop_requested()) {
        p.status = Status::cancelled;
        out.error.reset();
    } else
        p.status = out.error                                            ? Status::failed
                   : (p.warnings || p.meshes.failed || p.failed_assets) ? Status::partial
                                                                        : Status::complete;
#ifdef UNWEAVE_WITH_SHADER
    if (p.status == Status::complete && p.analysis.limited())
        p.status = Status::partial;
#endif
    if (!out.items.empty()) {
        if (p.status == Status::complete) {
            if (std::ranges::all_of(out.items,
                                    [](auto& i) { return i.progress.status == Status::failed; }))
                p.status = Status::failed;
            else if (std::ranges::any_of(
                         out.items, [](auto& i) { return i.progress.status != Status::complete; }))
                p.status = Status::partial;
        }
        p.elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        if (publish)
            publish(p);
    } else
        update();
    return out;
}
Run run(const Request& request, std::stop_token stop,
        const std::function<void(const Progress&)>& publish, const OnMap& on_map) {
    return execute_request(nullptr, request, stop, publish, on_map);
}
Run run_map(asset::Session& session, std::string world, std::stop_token stop, int workers) {
    return execute_request(
        &session,
        Request{.world = std::move(world), .workers = workers, .until = Endpoint::extract}, stop,
        {}, {});
}
} // namespace unweave
