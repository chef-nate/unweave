#pragma once

#include <cstdint>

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

struct Bridge {
    void* (*open)(const PathView*, int, std::int64_t*, char*, int);
    int (*discover)(void*, int, void*, Receive, char*, int);
    int (*read)(void*, const PathView*, int, void*, ReceiveRead, char*, int);
    void (*close)(void*);
};
const Bridge& bridge();
} // namespace unweave::asset
