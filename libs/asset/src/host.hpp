#pragma once

#include <cstdint>
#include <unweave/asset.hpp>

namespace unweave::asset {
struct PathView {
    const char8_t* data;
    std::int32_t length;
};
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
    mesh_issue
};
struct SceneRow {
    Transform relative, world;
    SceneKind kind;
    int index, slot, link, flags;
    int path_size, type_size, extra_size;
};
using ReceiveScene = int (*)(void*, const char*, int, const SceneRow*, int);

struct Bridge {
    void* (*open)(const PathView*, int, std::int64_t*, char*, int);
    int (*discover)(void*, int, void*, Receive, char*, int);
    int (*read)(void*, const PathView*, int, void*, ReceiveRead, char*, int);
    int (*level)(void*, const PathView*, const Transform*, int, Coverage*, int, void*, ReceiveScene,
                 char*, int);
    void (*close)(void*);
};
const Bridge& bridge();
} // namespace unweave::asset
