#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace unweave::asset {
struct FrozenShader {
    uint64_t type;
    int frequency, resource;
    uint32_t sort_key, layout_hash;
    int root_buffer;
    std::vector<uint64_t> buffer_types;
    std::vector<int> buffer_indices;
    struct Binding {
        int offset, index, type;
    };
    std::vector<Binding> bindings;
};
struct FrozenSlot {
    int permutation;
    std::optional<FrozenShader> shader;
};
struct FrozenMap {
    std::optional<uint64_t> vertex_factory; // Root has no mesh context.
    std::vector<FrozenSlot> standalone;
    struct Pipeline {
        uint64_t type;
        std::vector<FrozenSlot> stages;
    };
    std::vector<Pipeline> pipelines;
};
struct FrozenMetadata {
    int alignment;
    uint32_t flags;
    struct Name {
        std::string name;
        std::vector<int> offsets;
    };
    struct VTable {
        uint64_t type;
        std::vector<std::array<int, 2>> patches;
    };
    struct Dependency {
        std::string name;
        uint32_t size;
        std::string hash;
    };
    std::vector<Name> script, minimal;
    std::vector<VTable> vtables;
    std::vector<uint64_t> types, factories;
    std::vector<Dependency> dependencies;
    FrozenMap root;
    std::vector<FrozenMap> meshes;
};
struct ShaderMap {
    std::string hash;
    uint32_t first, count;
};
struct ShaderEntry {
    std::string hash;
    uint32_t frequency, group, offset, size;
};
struct ShaderGroup {
    std::array<uint8_t, 12> chunk;
    uint32_t first, count, unpacked, packed;
};
struct ShaderArchive {
    std::string container, path;
    std::vector<ShaderMap> maps;
    std::vector<ShaderEntry> shaders;
    std::vector<ShaderGroup> groups;
    std::vector<uint32_t> indices;
};
struct PackageMaps {
    uint64_t id;
    std::string container;
    std::vector<std::string> hashes;
};
struct PipelineState {
    uint32_t key, offset, size;
    int cull;
    uint32_t kind;
    std::vector<std::string> stages; // Compute, or VS PS GS MS AS including zero hashes.
};
struct PipelineCache {
    std::string container, path;
    uint32_t game, platform;
    uint64_t toc;
    std::vector<PipelineState> states;
    std::vector<uint8_t> bytes;
};
struct ShaderCatalog {
    std::vector<ShaderArchive> archives;
    std::vector<PackageMaps> packages;
    std::vector<PipelineCache> pipelines;
    std::vector<std::string> issues;
};
struct ShaderPayload {
    std::string container;
    std::array<uint8_t, 12> chunk;
    std::vector<uint8_t> bytes;
    std::span<const uint8_t> member(const ShaderArchive&, size_t shader) const;
};
struct ShaderWrapper {
    uint32_t table_bits;
    std::array<std::vector<uint32_t>, 5> tables; // SRV, sampler, UAV, layout hashes, texture.
    struct Binding {
        uint32_t table, slot, resource, bind;
    };
    std::vector<Binding> bindings;
    struct Record {
        uint8_t key;
        size_t offset, size;
    };
    std::vector<Record> optional;
    std::vector<std::string> names;
    std::array<uint8_t, 5> counts; // Flags, samplers, SRVs, CBVs, UAVs.
    size_t code_offset, code_size, dxil_offset, dxil_size;
    uint32_t stage;
};
std::expected<ShaderWrapper, std::string> read_wrapper(std::span<const uint8_t> member);
} // namespace unweave::asset
