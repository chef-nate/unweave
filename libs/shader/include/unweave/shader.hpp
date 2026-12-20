#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unweave/computation.hpp>
#include <vector>

namespace unweave::shader {
enum class Stage { pixel = 0, vertex = 1, geometry = 2, compute = 5 };
constexpr std::string_view stage_name(Stage stage) {
    switch (stage) {
    case Stage::vertex:
        return "vs";
    case Stage::pixel:
        return "ps";
    case Stage::geometry:
        return "gs";
    case Stage::compute:
        return "cs";
    }
    return {};
}
struct Geometry {
    uint32_t primitive, max_vertices, streams, topology, instances;
};
struct Compute {
    std::array<uint32_t, 3> threads;
    uint32_t wave_size{}; // Zero when unconstrained.
};
struct Version {
    uint32_t major, minor;
    bool operator==(const Version&) const = default;
};
struct Options {
    std::optional<Stage> stage;
    std::optional<Version> model;
    std::span<const Component> outputs{}; // Empty selects all declared components.
};
enum class Failure { malformed, unsupported, mismatch };
struct Error {
    Failure kind;
    std::string message;
};

struct Range {
    size_t offset, size; // Relative to the DXBC container.
};
struct SignatureRow {
    std::string name;
    uint32_t index, stream, reg, system_value, component_type, min_precision;
    uint8_t mask, exclusive_mask;    // Read on input, never written on output.
    std::optional<uint32_t> element; // Matched DXIL ID in this direction.
};
// Component, semantic, interpolation and resource kind codes use the DXIL schema.
struct SignatureElement {
    uint32_t id;
    std::string name;
    uint32_t component, semantic, interpolation;
    std::vector<uint32_t> indices;
    uint32_t rows, columns, stream{};
    int32_t start_row, start_column;             // -1 for unallocated elements.
    std::optional<uint32_t> usage, dynamic_mask; // Relative to the element.
};
enum class ResourceClass { srv, uav, cbuffer, sampler };
struct Binding {
    ResourceClass category;
    uint32_t id, space, lower, count, kind; // UINT32_MAX count is unbounded.
    uint32_t upper() const { return count == UINT32_MAX ? UINT32_MAX : lower + (count - 1); }
    bool operator==(const Binding&) const = default;
};
struct Resource {
    Binding binding;
    std::string name, type;
    std::optional<uint32_t> samples, component, stride, bytes, sampler_kind, feedback;
    bool coherent{}, counter{}, raster_ordered{}, atomic64{}, reorder_coherent{};
};
struct Field {
    std::string name, type;
    std::optional<uint32_t> offset, component, vector_size;
    std::optional<std::array<uint32_t, 3>> matrix; // Rows, columns, orientation.
    bool precise{};
};
struct TypeAnnotation {
    std::string type;
    uint32_t bytes;
    std::vector<Field> fields;
};
struct Reflection {
    struct Name {
        size_t resource; // Index in Program::resources, only for consistent rows.
        std::string name, type;
    };
    std::vector<Name> names;
    std::vector<TypeAnnotation> types;
};
struct Precision {
    Site site;
    bool marked : 1, precise : 1;
    bool reassociate : 1, no_nan : 1, no_inf : 1, no_signed_zero : 1, reciprocal : 1, contract : 1,
        approximate : 1;
};
struct Properties {
    std::array<uint32_t, 2> words;
    uint32_t kind, alignment_log2;
    bool uav, raster_ordered, coherent, comparison_or_counter, reorder_coherent;
    std::optional<uint32_t> component, components, samples, stride, bytes, feedback;
};
struct Handle {
    enum class Origin { range_id, binding, resource_heap, sampler_heap, annotation };
    Site site;
    Origin origin;
    std::optional<size_t> resource;              // Program::resources for a declared range.
    std::optional<uint32_t> index, array_offset; // Absolute index and checked relative offset.
    std::optional<Site> dynamic_index;
    bool nonuniform{};
    std::optional<size_t> source; // Program::handles for an annotation.
    std::optional<Properties> properties;
    NodeId node = NodeId::none;
};
struct Sample {
    Site site;
    uint32_t opcode;
    std::optional<size_t> texture, sampler; // Indices in Program::handles.
    NodeId node = NodeId::none;
    bool comparison{};
};
struct Program {
    Stage stage;
    Version model, dxil;
    std::string layout;
    bool legacy_override{};
    std::optional<Version> validator;
    std::string entry;
    uint64_t flags{};
    std::vector<uint32_t> other_properties;
    std::vector<std::string> attributes;
    std::vector<SignatureElement> inputs, outputs;
    std::vector<Resource> resources;
    std::vector<TypeAnnotation> types;
    std::vector<Precision> precision;
    std::vector<Handle> handles;
    std::vector<Sample> samples;
    std::vector<Issue> issues;
    std::optional<Geometry> geometry;
    std::optional<Compute> compute;
    Graph graph;
};
struct Analysis {
    std::shared_ptr<const Program> program;
    Range bitcode;
    std::optional<Range> psv;
    std::optional<uint64_t> features; // Container SFI0, separate from entry flags.
    std::vector<SignatureRow> inputs, outputs;
    std::optional<Reflection> reflection;
    std::vector<std::string> diagnostics;
};

std::expected<Analysis, Error> analyse(std::span<const uint8_t> container, Options options = {});
} // namespace unweave::shader
