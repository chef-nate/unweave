#include "cook.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unordered_set>

using namespace unweave::asset;

namespace {
int rss(std::string_view field = "VmRSS:") {
    std::ifstream status("/proc/self/status");
    std::string key;
    while (status >> key) {
        if (key == field) {
            int kb = 0;
            status >> kb;
            return kb / 1024;
        }
        std::getline(status, key);
    }
    return 0;
}

std::string folded(std::string path) {
    for (auto& c : path)
        c = std::tolower(static_cast<unsigned char>(c));
    return path;
}

// Optional snapshot validation. All data comes from the same public session calls.
bool cohort(const Inputs& inputs, int workers, int passes) {
    using Clock = std::chrono::steady_clock;
    auto session = Session::open(inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    auto inventory = (*session)->discover();
    if (!inventory)
        throw std::runtime_error(inventory.error().message);
    auto elapsed = inventory->elapsed;
    std::vector<std::string> maps;
    for (const auto& container : inventory->containers)
        for (const auto& package : container.packages) {
            if (!package.path.ends_with(".umap"))
                continue;
            std::string map = package.path;
            if (map.starts_with("ShooterGame/Content/"))
                map.replace(0, std::string_view("ShooterGame/Content/").size(), "/Game/");
            else if (map.starts_with("Engine/Content/"))
                map.replace(0, std::string_view("Engine/Content/").size(), "/Engine/");
            else
                throw std::runtime_error("Unknown map mount " + map);
            map.resize(map.size() - 5);
            maps.push_back(map + "." + map.substr(map.rfind('/') + 1));
        }
    inventory->containers.clear();
    std::ranges::sort(maps);
    auto start = Clock::now();
    auto init = (*session)->read("/Game/Maps/Init/Init");
    if (!init)
        throw std::runtime_error(init.error().message);
    auto warm = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    std::cout << "host/init/mount/discover/first virtual package ms "
              << elapsed.hosting.count() / 1000000 << " "
              << elapsed.initialization.count() / 1000000 << " "
              << elapsed.mounting.count() / 1000000 << " " << elapsed.discovery.count() / 1000000
              << " " << warm.count() << " RSS MiB " << rss() << '\n';
    bool ok = true;
    for (int pass = 0; pass < passes; ++pass) {
        std::unordered_set<std::string> sampled;
        std::unordered_map<std::string, size_t> formats;
        std::unordered_set<std::string> seen;
        size_t placements = 0, matched = 0, stacks = 0, remaps = 0, nonempty = 0, defaults = 0;
        size_t inherited_meshes = 0, inherited_overrides = 0, clusters = 0, culls = 0,
               visibility = 0;
        std::cout << "mesh name placed instances hism custom paint null requested partial failed "
                     "available unavailable wide sections vertices triangles ms "
                     "allocated_MiB RSS_MiB peak_MiB\n";
        std::cout << "world unique occurrences streams actors components links depth sockets "
                     "absolute moved nested cross issues nulls other models ms RSS_MiB\n";
        auto run = [&](const std::string& path) {
            auto result = unweave::run_map(**session, path, {}, workers);
            if (result.error) {
                std::cerr << result.error->message << '\n';
                ok = false;
                return;
            }
            auto& p = result.progress;
            for (auto& [_, material] : result.materials) {
                if (!material)
                    continue;
                defaults += material->defaults.size();
                remaps += material->remap.has_value();
                nonempty += material->remap && !material->remap->empty();
                for (auto& f : material->properties)
                    if (f.name == "MaterialLayers.Layers.Count" && std::get<int>(f.value) > 0)
                        ++stacks;
                ok &= material->issues.empty();
            }
            placements += p.placements;
            matched += p.matched_resources;
            for (auto& l : result.scene.levels)
                for (auto& [id, fields] : l.environment)
                    for (auto& field : fields)
                        if (!field.unsupported.empty())
                            std::cout << "unsupported " << field.name << " " << field.unsupported
                                      << "\n";
            for (auto& [path, t] : result.textures)
                if (t) {
                    ++formats[t->format.empty() ? t->identity.class_name : t->format];
                    if (!t->mips.empty() &&
                        sampled.insert(t->format + " " + t->identity.class_name).second) {
                        auto mip = (*session)->read_texture(path, 0);
                        if (!mip)
                            throw std::runtime_error(mip.error().message);
                        auto surface = decode(*mip);
                        if (!surface)
                            throw std::runtime_error(surface.error().message);
                        std::cout << "surface " << path << " " << t->format << " " << t->slices
                                  << " " << surface->pixels.size() << "\n";
                    }
                }
            auto* scene = &result.scene;
            auto& geometry = result.geometry;
            auto& stats = p.meshes;
            auto mesh_ms = p.geometry * 1000;
            auto ms = std::chrono::duration<double, std::milli>(p.traversal * 1000);
            std::cout << "assets " << path << " " << p.materials << " " << p.textures << " "
                      << p.resources << " " << p.matched_resources << " " << p.failed_assets << " "
                      << p.builds << " " << p.lit_lods << " " << p.environment << " "
                      << p.unsupported_fields << " " << stats.bodies << " " << stats.opaque << " "
                      << p.elapsed << " " << p.material_read << " " << p.texture_metadata << " "
                      << p.shader_read << "\n";
            for (auto& d : result.diagnostics)
                if (d.phase >= unweave::Phase::materials)
                    std::cerr << path << " " << d.message << '\n';
            ok &= !p.failed_assets && p.archives == 28 && p.resources == p.matched_resources;
            auto memory = rss();
            auto name = path.substr(path.rfind('.') + 1);
            size_t placed = 0, instances = 0, hism = 0, custom = 0, paint = 0, missing_mesh = 0,
                   unavailable = 0, wide = 0;
            for (auto& l : scene->levels)
                for (auto& m : l.meshes) {
                    placed += m.placement_count();
                    inherited_meshes += m.mesh_source && !m.mesh_source->empty() && m.mesh.target;
                    inherited_overrides +=
                        m.overrides_source && !m.overrides_source->empty() && !m.overrides.empty();
                    clusters += m.clusters.size();
                    culls += m.start_cull_distance || m.end_cull_distance;
                    visibility += m.visible || m.hidden_in_game || m.render_in_main_pass;
                    instances += m.instances.size();
                    hism += m.kind == MeshKind::hierarchical;
                    custom += m.custom_data.size();
                    ok &= m.issues.empty();
                    if (!m.custom_data.empty()) {
                        for (size_t i = 0; i < m.instances.size(); ++i) {
                            auto values = m.custom_values(i).value();
                            ok &= values.data() == m.custom_data.data() + i * values.size();
                            ok &= std::ranges::all_of(values,
                                                      [](float v) { return std::isfinite(v); });
                        }
                        std::cout << "custom " << l.components.at(m.component).identity.path
                                  << " instances " << m.instances.size() << " stride "
                                  << m.custom_stride.value() << " first " << m.custom_data.front()
                                  << " last " << m.custom_data.back() << '\n';
                    }
                    for (auto& instance : m.instances)
                        ok &= instance.world.has_value() ==
                              l.components.at(m.component).world.has_value();
                    missing_mesh += m.mesh.package_index == 0;
                    for (auto& lod : m.lods)
                        paint += !lod.override_colors.empty();
                    for (auto& issue : m.issues)
                        std::cerr << name << " " << l.components.at(m.component).identity.path
                                  << " " << issue << '\n';
                    if (m.mesh.target && !geometry.contains(m.mesh.target->path))
                        ok = false;
                }
            bool uv3 = false;
            for (auto& [key, mesh] : geometry) {
                if (!mesh) {
                    std::cerr << mesh.error().message << '\n';
                    ok = false;
                    continue;
                }
                if (mesh->identity.path != key ||
                    std::ranges::any_of(mesh->issues,
                                        [](auto& issue) { return issue != "Empty convex shape"; }))
                    ok = false;
                if (mesh->lods.empty() || !mesh->lods.front().available()) {
                    std::cerr << "Missing base geometry " << key << '\n';
                    ok = false;
                }
                if (key.ends_with(".Shell_9_BackPathToBWallRightDuB"))
                    uv3 = mesh->lods.front().uv_channels >= 4;
                for (auto& issue : mesh->issues)
                    std::cerr << name << " " << key << " " << issue << '\n';
                for (auto& lod : mesh->lods) {
                    wide += lod.indices.source_bits == 32;
                    if (lod.available())
                        ok &= lod.indices.source_bits == 32 ||
                              (lod.indices.source_bits == 16 &&
                               std::ranges::max(lod.indices.values) <= 65535);
                    if (lod.available())
                        ok &= lod.issues.empty();
                    else
                        ok &= lod.positions.empty() && lod.basis.empty() &&
                              lod.indices.values.empty() && !lod.sections.empty() &&
                              lod.issues == std::vector<std::string>{"LOD cooked out"};
                    if (!lod.available())
                        ++unavailable;
                    if (lod.available())
                        for (auto& issue : lod.issues)
                            std::cerr << name << " " << key << " " << issue << '\n';
                }
            }
            std::cout << "mesh " << name << " " << placed << " " << instances << " " << hism << " "
                      << custom << " " << paint << " " << missing_mesh << " " << stats.requested
                      << " " << stats.partial << " " << stats.failed << " " << stats.lods << " "
                      << unavailable << " " << wide << " " << stats.sections << " "
                      << stats.vertices << " " << stats.triangles << " " << mesh_ms << " "
                      << (stats.allocated_bytes >> 20) << " " << memory << " " << rss("VmHWM:")
                      << std::endl;
            int nulls = 0, others = 0, models = 0, missing = 0;
            int streams = 0, actors = 0, components = 0, links = 0, deep = 0, sockets = 0,
                absolute = 0, moved = 0, issues = 0, cross = 0, nested = 0;
            std::unordered_set<std::string> unique;
            for (const auto& level : scene->levels) {
                unique.insert(level.world.path);
                seen.insert(folded(level.world.path));
                const auto& stats = level.coverage;
                nulls += stats.null_actors;
                others += stats.non_components;
                if (stats.actor_slots != int(level.actors.size()) + stats.null_actors ||
                    stats.duplicate_actors || stats.null_streams ||
                    stats.stream_slots != int(level.streams.size())) {
                    std::cerr << "Unexpected skipped slots in " << level.world.path << '\n';
                    ok = false;
                }
                for (auto& message : level.issues) {
                    if (!message.contains("Skeletal socket or bone"))
                        ok = false;
                    std::cerr << message << '\n';
                }
                issues += level.issues.size();
                actors += level.actors.size();
                components += level.components.size();
                streams += level.streams.size();
                if (&level != &scene->levels.front())
                    nested += level.streams.size();
                for (auto& stream : level.streams) {
                    if (!stream.level) {
                        ok = false;
                        continue;
                    }
                    auto& dest = scene->levels.at(*stream.level);
                    if (folded(dest.world.path) != folded(stream.world) ||
                        dest.placement != stream.world_transform)
                        ok = false;
                    cross += dest.world.container != level.world.container;
                    moved += stream.relative != Transform{};
                }
                std::unordered_map<int, const Component*> by_id;
                std::unordered_set<int> owners;
                for (auto& a : level.actors)
                    owners.insert(a.identity.export_index);
                for (auto& c : level.components)
                    by_id.emplace(c.identity.export_index, &c);
                if (owners.size() != level.actors.size() || by_id.size() != level.components.size())
                    ok = false;
                for (auto& a : level.actors)
                    if (a.root_export &&
                        by_id.at(*a.root_export)->actor_export != a.identity.export_index)
                        throw std::runtime_error("Wrong root owner " + a.identity.path);
                for (auto& c : level.components) {
                    if (c.actor_export && !owners.contains(*c.actor_export))
                        ok = false;
                    models += !c.actor_export;
                    missing += c.relative.has_value() && !c.world.has_value();
                    links += c.parent_export.has_value();
                    sockets += !c.socket.empty();
                    absolute += c.absolute_location || c.absolute_scale || c.absolute_rotation;
                    if (!c.socket.empty() && c.world)
                        ok = false;
                    if (c.relative && c.world) {
                        if ((c.absolute_location &&
                             c.relative->translation != c.world->translation) ||
                            (c.absolute_rotation && c.relative->rotation != c.world->rotation) ||
                            (c.absolute_scale && c.relative->scale != c.world->scale))
                            throw std::runtime_error("Absolute channel changed " + c.identity.path);
                    }
                    int depth = 0;
                    auto node = &c;
                    while (node->parent_export) {
                        if (++depth > int(by_id.size()))
                            throw std::runtime_error("Cycle " + c.identity.path);
                        node = by_id.at(*node->parent_export);
                    }
                    deep = std::max(deep, depth);
                }
            }
            ok &= issues == sockets && missing == sockets && moved == 0;
            if (name == "Canyon" && !uv3)
                throw std::runtime_error("Missing Canyon UV3 control");
            if (name == "Triad") {
                int caches = 0;
                for (const auto& level : scene->levels)
                    for (const auto& actor : level.actors)
                        if (actor.identity.class_name == "EngageDistanceCache_BotTrainingMatch_C") {
                            ++caches;
                            ok &= actor.root_export == 6;
                        }
                ok &= caches == 2;
            }
            if (name == "HURM_Helix")
                ok &= custom == 39;
            if (name == "NPEV2")
                ok &= wide == 1;
            if (name == "Rook")
                ok &= placed == 9633 && paint == 1111 && stats.requested == 1215;
            if (name == "Bonsai")
                ok &= placed == 10998 && paint == 353 && stats.requested == 1256;
            if (name == "Plummet")
                ok &= placed == 10049 && hism == 1126 && stats.requested == 1375;
            if (name == "Rook")
                ok &= models == 6 && deep == 4 && cross == 1;
            if (name == "Bonsai")
                ok &= models == 5 && cross == 1;
            if (name == "Plummet")
                ok &= components == 10866 && cross == 1;
            if (name == "Infinity")
                ok &= nested == 1 && unique.size() == 41 && scene->levels.size() == 42;
            if (name == "NPEV2")
                ok &= nested == 13 && unique.size() == 53 && scene->levels.size() == 66 &&
                      sockets == 3 && absolute == 3;
            if (name == "Range" || name == "RangeV2")
                ok &= sockets == 1 && deep == 4;
            if (name == "Port")
                ok &= absolute == 16;
            std::cout << name << " " << unique.size() << " " << scene->levels.size() << " "
                      << streams << " " << actors << " " << components << " " << links << " "
                      << deep << " " << sockets << " " << absolute << " " << moved << " " << nested
                      << " " << cross << " " << issues << " " << nulls << " " << others << " "
                      << models << " " << std::round(ms.count() * 10) / 10 << " " << memory
                      << std::endl;
        };
        // Start with entry worlds, then exercise every uncovered file independently.
        for (auto& map : maps) {
            auto stem = map.substr(map.rfind('.') + 1);
            auto parent = std::filesystem::path(map).parent_path().filename().string();
            if ((folded(stem) == folded(parent) && stem != "AuxiliaryZones") ||
                (stem.starts_with("Skirmish_") && stem.size() == 10) || stem == "Range" ||
                stem == "RangeV2" || stem == "MainMenuV2" ||
                stem == "CharacterSelectPersistentLevel")
                run(map);
        }
        for (auto& map : maps)
            if (!seen.contains(folded(map)))
                run(map);
        for (auto& [format, total] : formats)
            std::cout << "format " << format << " " << total << "\n";
        std::cout << "defaults " << defaults << " stacks " << stacks << " remaps " << remaps
                  << " populated " << nonempty << '\n';
        std::cout << "placements " << placements << " matched " << matched << '\n';
        ok &= defaults == 61661 && stacks == 222 && remaps == 15245 && nonempty == 263;
        ok &= placements == 197937 && matched == 46744;
        ok &= inherited_meshes == 21684 && inherited_overrides == 15682 && clusters == 34057 &&
              culls == 18 && visibility == 20464;
        std::cout << "inherited meshes " << inherited_meshes << " override arrays "
                  << inherited_overrides << " cluster nodes " << clusters << " cull settings "
                  << culls << " visibility settings " << visibility << '\n';
        std::cout << "covered " << seen.size() << " of " << maps.size() << " RSS after release "
                  << rss() << '\n';
        ok &= maps.size() == 927 &&
              std::ranges::all_of(maps, [&](auto& map) { return seen.contains(folded(map)); });
    }
    return ok;
}
} // namespace
int main(int argc, char** argv) try {
    auto inputs = cook_inputs();
    if (!inputs)
        throw std::runtime_error("Set UNWEAVE_CONTAINERS for cohort validation");
    auto count = [](std::string_view arg) {
        int value{};
        auto [end, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), value);
        return ec == std::errc{} && end == arg.data() + arg.size() ? value : 0;
    };
    int workers = argc > 1 ? count(argv[1]) : 1;
    int passes = argc > 2 ? count(argv[2]) : 2;
    if (argc > 3 || workers < 1 || workers > mesh_batch_size || passes < 1)
        throw std::runtime_error("Expected [workers [passes]] with positive counts");
    return !cohort(*inputs, workers, passes);
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
