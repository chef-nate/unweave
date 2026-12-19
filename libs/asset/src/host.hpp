#pragma once

#include <cstdint>
#include <mutex>
#include <unweave/asset.hpp>

namespace unweave::asset {
struct PathView {
    const char8_t* data;
    std::int32_t length;
};
inline std::string copy_text(PathView view) {
    return {reinterpret_cast<const char*>(view.data), static_cast<size_t>(view.length)};
}
enum class RowKind : std::int32_t { pak, io_store, container };
struct Row {
    std::uint64_t id;
    std::int32_t length;
    RowKind kind;
};
using Receive = int (*)(void*, const char*, int, const Row*, int);

struct ReadResult {
    PathView file, name, container, object, type, field, target, target_type, target_container;
    std::uint64_t id;
    std::int32_t has_id, exports, imports, index, properties, target_index;
};
using ReceiveRead = int (*)(void*, const ReadResult*);

enum class SceneKind : int {
    world,
    level,
    stream,
    actor,
    component,
    primitive,
    issue,
    mesh,
    material_override,
    instances,
    custom,
    sorted,
    reorder,
    lod,
    colors,
    painted,
    mesh_issue,
    sources,
    cull,
    built,
    clusters,
    visibility,
    registry,
    environment,
    body
};
struct SceneRow {
    Transform relative, world;
    SceneKind kind;
    int index, slot, link, flags;
    int path_size, type_size, extra_size;
};
using ReceiveScene = int (*)(void*, const char*, int, const SceneRow*, int);

struct MeshInfo {
    PathView path, type, container, slot;
    int index, link, has_bounds, shared, collision, lightmap, has_lightmap;
    std::uint32_t nanite;
    Bounds bounds;
    int body, has_uv, initialized, override_densities;
    std::array<float, 4> densities;
};
struct LodData {
    int sections, positions, basis, channels, colors;
    int indices[6], widths[6], missing;
    int full, high, has_screen;
    float screen, deviation;
    Section* section_data;
    Vector3* position_data;
    PackedBasis* basis_data;
    std::array<float, 2>* uv_data;
    Color* color_data;
    std::uint32_t* index_data[6];
};
using ReceiveMesh = int (*)(void*, const MeshInfo*);
using ReserveLod = int (*)(void*, LodData*);
extern std::mutex provider_mutex;
struct TextureInfo {
    PathView path, type, container, format, compression, filter, group, x, y, z;
    int index, width, height, slices, first, srgb, cube, vt, count, length;
    const std::uint8_t* bytes;
};
using ReceiveTexture = int (*)(void*, const TextureInfo*, const Mip*);
struct Bridge {
    void* (*open)(const PathView*, int, std::int64_t*, char*, int);
    int (*discover)(void*, int, void*, Receive, char*, int);
    int (*read)(void*, const PathView*, int, void*, ReceiveRead, char*, int);
    int (*level)(void*, const PathView*, const Transform*, int, Coverage*, int, void*, ReceiveScene,
                 char*, int);
    int (*mesh)(void*, const PathView*, int, int, void*, ReceiveMesh, ReserveLod,
                int (*)(void*, const uint8_t*, int), std::uint64_t*, char*, int);
    int (*texture)(void*, const PathView*, int, int, int, void*, ReceiveTexture, char*, int);
    int (*decode_blocks)(int, int, int, const std::uint8_t*, int, std::uint8_t*, int, char*, int);
    int (*material)(void*, const PathView*, void*, int (*)(void*, const uint8_t*, int), char*, int);
    int (*catalog)(void*, void*,
                   int (*)(void*, int, const PathView*, const PathView*, const uint8_t*, int),
                   char*, int);
    int (*group)(void*, const PathView*, const uint8_t*, int, int, void*,
                 int (*)(void*, const PathView*, const uint8_t*, int), char*, int);
    void (*close)(void*);
};
const Bridge& bridge();
} // namespace unweave::asset
