#include "reader.hpp"
#include <algorithm>
#include <format>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/task_arena.h>
#include <oneapi/tbb/task_group.h>
#include <unordered_map>

namespace unweave::asset {
namespace {
static_assert(sizeof(Section) == 40 && sizeof(PackedBasis) == 8 && sizeof(Vector3) == 12 &&
              sizeof(Color) == 4);

int collision(void* context, const uint8_t* data, int length) noexcept {
    try {
        auto& mesh = *static_cast<StaticMesh*>(context);
        Reader r{{data, size_t(std::abs(length))}};
        if (length < 0) {
            mesh.issues.push_back("Collision: " + r.text());
            return 0;
        }
        mesh.complex_collision = r.link();
        if (!r.byte()) {
            if (mesh.body_setup.target)
                mesh.issues.emplace_back("Missing BodySetup data");
            return 0;
        }
        auto& c = mesh.collision.emplace();
        c.guid = r.text();
        c.trace = r.text();
        c.physics = r.text();
        c.response = r.text();
        if (r.byte())
            c.defaults = BodySettings{r.text(), r.text(), r.text()};
        c.opaque = r.rows([&] {
            auto name = r.text();
            int bytes = r.number();
            uint64_t offset = r.word();
            offset |= uint64_t(r.word()) << 32;
            return Collision::Cooked{std::move(name), bytes, std::bit_cast<int64_t>(offset),
                                     r.word()};
        });
        auto vector = [&] { return Vector3{r.real(), r.real(), r.real()}; };
        while (auto tag = r.byte()) {
            auto& s = c.shapes.emplace_back();
            s.name = r.text();
            s.enabled = r.text();
            s.rest_offset = r.real();
            s.contributes_mass = r.byte();
            switch (tag) {
            case 1:
                s.geometry = CollisionShape::Box{vector(), vector(), vector()};
                break;
            case 2:
                s.geometry = CollisionShape::Sphere{vector(), r.real()};
                break;
            case 3:
            case 4:
                s.geometry = CollisionShape::Capsule{
                    vector(), vector(), r.real(), tag == 4 ? std::optional(r.real()) : std::nullopt,
                    r.real()};
                break;
            case 5: {
                auto& hull = s.geometry.emplace<CollisionShape::Convex>();
                hull.local.translation = vector();
                for (auto& v : hull.local.rotation)
                    v = r.real();
                hull.local.scale = vector();
                hull.vertices = r.rows(vector);
                hull.indices = r.rows([&] { return r.number(); });
                if (hull.vertices.empty() && hull.indices.empty())
                    mesh.issues.emplace_back("Empty convex shape");
                else if (hull.vertices.empty() || hull.indices.size() % 3 ||
                         std::ranges::any_of(hull.indices, [&](int i) {
                             return i < 0 || size_t(i) >= hull.vertices.size();
                         }))
                    mesh.issues.emplace_back(
                        std::format("Invalid convex shape ({} vertices, {} indices)",
                                    hull.vertices.size(), hull.indices.size()));
                break;
            }
            default:
                return -1;
            }
        }
        return r.input.empty() ? 0 : -1;
    } catch (...) {
        return -1;
    }
}
int metadata(void* context, const MeshInfo* info) noexcept {
    try {
        auto& mesh = *static_cast<StaticMesh*>(context);
        ObjectIdentity id{copy_text(info->path), copy_text(info->type), copy_text(info->container),
                          info->index};
        if (mesh.identity.path.empty()) {
            if (id.path.empty() || id.export_index < 0)
                return -1;
            mesh.identity = std::move(id);
            if (info->has_bounds)
                mesh.bounds = info->bounds;
            mesh.shared_lighting = info->shared;
            mesh.nanite_triangles = info->nanite;
            mesh.collision_lod = info->collision;
            if (info->has_lightmap)
                mesh.lightmap_coordinate = info->lightmap;
        } else {
            ObjectLink link{.package_index = info->link};
            if (info->index >= 0)
                link.target = std::move(id);
            else if (info->link)
                mesh.issues.push_back(info->body
                                          ? "Unresolved body setup"
                                          : "Unresolved material slot " + copy_text(info->slot));
            if (info->body)
                mesh.body_setup = std::move(link);
            else {
                auto& slot = mesh.materials.emplace_back();
                slot.name = copy_text(info->slot);
                slot.material = std::move(link);
                if (info->has_uv)
                    slot.uv_info = UVChannelInfo{bool(info->initialized),
                                                 bool(info->override_densities), info->densities};
            }
        }
        return 0;
    } catch (...) {
        return -1;
    }
}
std::array<IndexBuffer*, 6> buffers(MeshLOD& l) {
    return {&l.indices, &l.reversed, &l.depth, &l.reversed_depth, &l.wireframe, &l.adjacency};
}
int reserve_lod(void* context, LodData* data) noexcept {
    try {
        auto& l = static_cast<StaticMesh*>(context)->lods.emplace_back();
        if (data->channels < 0 || data->channels > 8 || data->basis < 0 ||
            data->basis > INT32_MAX / std::max(2, data->channels) || data->sections < 0 ||
            data->sections > INT32_MAX / 10 || data->positions < 0 || data->colors < 0)
            return -1;
        constexpr std::array reasons{"", "LOD cooked out", "Render data stripped",
                                     "Empty external bulk", "Missing external bulk"};
        if (data->missing)
            l.issues.emplace_back(reasons.at(data->missing));
        l.uv_channels = data->channels;
        l.full_precision_uvs = data->full;
        l.high_precision_tangents = data->high;
        l.max_deviation = data->deviation;
        if (data->has_screen)
            l.screen_size = data->screen;
        auto assign = [](auto& values, int count) {
            values.resize(count);
            return values.data();
        };
        data->section_data = assign(l.sections, data->sections);
        data->basis_data = assign(l.basis, data->basis);
        data->uv_data = assign(l.uvs, data->basis * data->channels);
        data->color_data = assign(l.colors, data->colors);
        data->position_data = assign(l.positions, data->positions);
        int i = 0;
        for (auto* buffer : buffers(l)) {
            if (data->indices[i] < 0)
                return -1;
            if (data->widths[i]) {
                if (data->widths[i] != 16 && data->widths[i] != 32)
                    return -1;
                buffer->source_bits = data->widths[i];
            }
            data->index_data[i] = assign(buffer->values, data->indices[i]);
            ++i;
        }
        return 0;
    } catch (...) {
        return -1;
    }
}
void validate(StaticMesh& mesh) {
    if (mesh.nanite_triangles)
        mesh.issues.emplace_back("Nanite representation unavailable");
    if (mesh.lods.empty())
        mesh.issues.emplace_back("No conventional LODs");
    for (auto& l : mesh.lods) {
        if (l.high_precision_tangents)
            l.issues.emplace_back("Reader quantized high precision tangent basis to 8 bits");
        for (size_t i = 0; i < l.sections.size(); ++i) {
            auto slot = l.sections[i].material_slot;
            if (size_t(slot) >= mesh.materials.size())
                l.issues.push_back(std::format("Section {} invalid slot {}", i, slot));
        }
        if (!l.available()) {
            if (l.positions.empty() && l.indices.values.empty() && !l.issues.empty())
                continue;
            l.issues.emplace_back(l.positions.empty() && l.basis.empty() && l.indices.values.empty()
                                      ? "No render buffers"
                                      : "Inconsistent render streams");
            continue;
        }
        if (!l.colors.empty() && l.colors.size() != l.positions.size())
            l.issues.emplace_back("Color count differs from vertex count");
        auto& indices = l.indices.values;
        for (size_t i = 0; i < l.sections.size(); ++i) {
            auto& s = l.sections[i];
            if (s.first_index < 0 || s.triangles < 0 || size_t(s.first_index) > indices.size() ||
                size_t(s.triangles) > (indices.size() - s.first_index) / 3) {
                l.issues.push_back(std::format("Section {} invalid index range", i));
                continue;
            }
            if (s.min_vertex < 0 || s.max_vertex < s.min_vertex ||
                size_t(s.max_vertex) >= l.positions.size() ||
                std::any_of(
                    indices.begin() + s.first_index,
                    indices.begin() + s.first_index + 3LL * s.triangles,
                    [&](auto v) {
                        return v < unsigned(s.min_vertex) || v > unsigned(s.max_vertex);
                    }))
                l.issues.push_back(std::format("Section {} invalid vertex range", i));
        }
    }
}
} // namespace
const ObjectLink& StaticMesh::material_for(const MeshComponent& component,
                                           const Section& section) const {
    const auto slot = static_cast<size_t>(section.material_slot);
    if (slot < component.overrides.size() && component.overrides[slot].package_index != 0)
        return component.overrides[slot];
    return materials.at(slot).material;
}
bool MeshLOD::accepts_paint(const ComponentLOD& component) const {
    return available() && std::ranges::all_of(sections, [&](auto& section) {
               return size_t(section.max_vertex) < component.override_colors.size();
           });
}
bool MeshLOD::available() const {
    return !sections.empty() && !indices.values.empty() && !positions.empty() &&
           positions.size() == basis.size() && uvs.size() == basis.size() * uv_channels;
}
TangentFrame PackedBasis::unpack() const {
    auto lane = [](uint32_t word, int i) {
        return float(static_cast<int8_t>(word >> (8 * i))) / 127.f;
    };
    TangentFrame f{};
    for (int i = 0; i < 3; ++i) {
        f.x[i] = lane(x, i);
        f.z[i] = lane(z, i);
    }
    f.sign = lane(z, 3);
    for (int i = 0; i < 3; ++i) {
        int j = (i + 1) % 3, k = (i + 2) % 3;
        f.y[i] = (f.z[j] * f.x[k] - f.z[k] * f.x[j]) * f.sign;
    }
    return f;
}
std::expected<StaticMesh, Error> Session::load_mesh(std::string_view path, uint64_t& allocated) {
    if (path.empty() || path.size() > INT32_MAX || path.contains('\0'))
        return std::unexpected(Error{Stage::reading, "Invalid mesh path"});
    PathView view{reinterpret_cast<const char8_t*>(path.data()), static_cast<int>(path.size())};
    StaticMesh mesh{};
    std::array<char, 2048> error{};
    {
        std::lock_guard guard(provider_mutex);
        if (bridge().mesh(handle_, &view, sizeof(MeshInfo), sizeof(LodData), &mesh, metadata,
                          reserve_lod, collision, &allocated, error.data(), error.size()))
            return std::unexpected(Error{Stage::reading, error.data()});
    }
    return mesh;
}
std::expected<StaticMesh, Error> Session::read_mesh(std::string_view path) {
    uint64_t allocated{};
    auto mesh = load_mesh(path, allocated);
    if (mesh)
        validate(*mesh);
    return mesh;
}
Geometry Session::read_meshes(const Scene& scene, std::stop_token stop,
                              const std::function<void(const MeshProgress&)>& progress,
                              int workers) {
    Geometry result;
    MeshProgress p;
    std::vector<const ObjectIdentity*> requests;
    std::unordered_map<std::string_view, const ObjectIdentity*> seen;
    for (auto& level : scene.levels)
        for (auto& m : level.meshes)
            if (m.mesh.target) {
                auto& id = *m.mesh.target;
                auto [it, inserted] = seen.emplace(id.path, &id);
                if (inserted)
                    requests.push_back(&id);
                else if (it->second && (it->second->container != id.container ||
                                        it->second->export_index != id.export_index))
                    it->second = nullptr;
            }
    p.requested = requests.size();
    result.reserve(p.requested);
    if (progress)
        progress(p);
    auto account = [&](const auto& mesh) {
        if (!mesh)
            ++p.failed;
        else {
            if (mesh->collision) {
                ++p.bodies;
                p.opaque += mesh->collision->opaque.size();
                for (auto& shape : mesh->collision->shapes) {
                    auto& g = shape.geometry;
                    if (std::holds_alternative<CollisionShape::Box>(g))
                        ++p.boxes;
                    else if (std::holds_alternative<CollisionShape::Sphere>(g))
                        ++p.spheres;
                    else if (auto* h = std::get_if<CollisionShape::Convex>(&g)) {
                        ++p.convex;
                        p.convex_vertices += h->vertices.size();
                    } else
                        ++p.capsules;
                }
            }
            bool partial = !mesh->issues.empty();
            for (auto& l : mesh->lods) {
                partial |= !l.issues.empty();
                if (!l.available())
                    continue;
                ++p.lods;
                p.sections += l.sections.size();
                p.vertices += l.positions.size();
                for (auto& s : l.sections)
                    if (s.triangles > 0)
                        p.triangles += s.triangles;
            }
            if (partial)
                ++p.partial;
            else
                ++p.complete;
        }
    };
    // Validate only detached meshes, then publish in request order.
    auto process = [&] {
        std::array<Geometry::mapped_type*, mesh_batch_size> batch;
        auto check = [&](int i) {
            if (*batch[i])
                validate(**batch[i]);
        };
        oneapi::tbb::task_group pending;
        for (size_t first = 0; first < requests.size() && !stop.stop_requested();
             first += mesh_batch_size) {
            int count = 0, scheduled = 0;
            auto end = std::min(first + mesh_batch_size, requests.size());
            for (size_t i = first; i < end && !stop.stop_requested(); ++i) {
                // Overlap the short validation loop with the last provider read.
                // Only the caller enters the provider or appends to the batch.
                if (workers > 1 && count && i + 1 == end) {
                    scheduled = count;
                    pending.run([check, count] { oneapi::tbb::parallel_for(0, count, check); });
                }
                auto* id = requests[i];
                uint64_t allocated{};
                auto& mesh = result.try_emplace(id->path).first->second;
                if (!seen.at(id->path))
                    mesh = std::unexpected(
                        Error{Stage::reading, "Conflicting mesh origins: " + id->path});
                else
                    mesh = load_mesh(id->path, allocated);
                p.allocated_bytes += allocated;
                if (mesh && (mesh->identity.container != id->container ||
                             mesh->identity.export_index != id->export_index))
                    mesh = std::unexpected(
                        Error{Stage::reading, "Resolved mesh origin changed: " + id->path});
                batch[count++] = &mesh;
            }
            for (int i = scheduled; i < count; ++i)
                check(i);
            if (scheduled)
                pending.wait();
            for (int i = 0; i < count; ++i)
                account(*batch[i]);
            if (progress)
                progress(p);
        }
    };
    if (workers > 1)
        oneapi::tbb::task_arena(std::min(workers, mesh_batch_size)).execute(process);
    else
        process();
    return result;
}
} // namespace unweave::asset
