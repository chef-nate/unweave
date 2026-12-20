#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace unweave::shader {
// Sites follow instruction order in the entry function. All indices are local to one program.
using Site = uint32_t;
enum class NodeId : uint32_t { none = UINT32_MAX };

struct Component {
    uint32_t element, row, column; // Signature ID and relative row and column.
    bool operator==(const Component&) const = default;
};
struct Issue {
    Site site;
    std::string message;
};

enum class Kind : uint8_t {
    constant,
    unused,
    undefined,
    poison,
    unwritten,
    instruction,
    dxil,
    input,
    handle,
    sample,
    read,
    store, // Observable DXIL resource write. Operands omit the opcode.
    projection,
    vector,
    table,  // Private scalar array in element order.
    lookup, // Dynamic: table and i32 index. Fixed: only the selected value.
    select,
    phi,
    edge,
    all,
    any,
    negate,
    equal,
    unsupported
};

struct ValueType {
    enum class Scalar { other, integer, floating };
    std::string name;
    Scalar scalar{};
    uint32_t bits{}, lanes{}; // Numeric element width and fixed lane count.
    bool operator==(const ValueType&) const = default;
};

// Local requirements on a node, union of possible requirements on a slice.
// A consumer checks them on the selected path and visit, even on a complete slice.
struct Requirements {
    enum Input : uint8_t {
        signature = 1,
        resource = 2,
        sample_pattern = 4,
        sample_index = 8,
        neighbours = 16
    };
    enum Condition : uint8_t {
        undefined = 1,
        poison = 2,
        unwritten = 4,
        bounds = 8,
        termination = 16,
        arithmetic = 32,
        invalid_access = 64
    };
    uint8_t inputs{}, conditions{};
    bool operator==(const Requirements&) const = default;
};

struct Node {
    Kind kind{};
    bool nuw : 1 {}, nsw : 1 {}, exact : 1 {}, disjoint : 1 {}, nonnegative : 1 {},
        same_sign : 1 {}, inbounds : 1 {}, nusw : 1 {};
    Requirements requirements;
    uint32_t type{}; // Graph::types
    Site site = UINT32_MAX;
    uint32_t block = UINT32_MAX;
    uint32_t first{}, count{};   // Ordered children in Graph::operands.
    uint32_t issue = UINT32_MAX; // Program::issues
    uint32_t dxil{};             // DXIL opcode for a dx.op call.
    // Instruction, handle, sample, read or edge table index. For a projection,
    // the field/lane number. For an input, the signature element ID.
    // Table: first definition site. Lookup: table NodeId, including on fixed loads.
    uint32_t index{};
    uint32_t lane = UINT32_MAX; // Scalarised vector operation or fixed table lane.
    uint64_t bits{};            // Exact scalar constant representation.
    bool operator==(const Node&) const = default;
};
struct Instruction {
    std::string opcode, predicate;
    uint32_t lanes{}; // Original vector result width for a scalarised instruction.
    bool operator==(const Instruction&) const = default;
};
struct Block {
    Site first;
    NodeId guard;
    enum class Cycle { none, natural, irreducible } cycle{};
    // Exact header visits per entry for a proven single-block recurrence.
    // Take external phi operands first, then update simultaneously on the self edge.
    uint32_t trip_count{};
    bool operator==(const Block&) const = default;
};
struct Edge {
    enum class Test { jump, when_true, when_false, case_value, otherwise };
    uint32_t from, to, successor;
    Test test;
    NodeId guard;
    bool operator==(const Edge&) const = default;
};
struct Use {
    NodeId user;
    uint32_t operand;
};
struct Slice {
    Requirements requirements;
    std::vector<NodeId> nodes;
    std::vector<uint32_t> issues;
    bool complete() const { return issues.empty(); }
};
struct Write {
    Site site;
    uint32_t block, element, column;
    NodeId row, value, guard;
    bool operator==(const Write&) const = default;
};
struct Discard {
    Site site;
    NodeId predicate, guard, effective;
    bool operator==(const Discard&) const = default;
};
struct Output {
    Component component;
    NodeId value, written, visible;
    bool operator==(const Output&) const = default;
};
struct Read {
    enum class Address {
        legacy_row,
        linear_bytes,
        typed_element,
        raw_bytes,
        structured,
        texel,
        unresolved
    };
    NodeId node;
    Site site;
    Address address;
    NodeId index, offset = NodeId::none;
    uint32_t width{}, stride{}, lane_stride{}, alignment{}; // Bytes, zero if unknown.
    uint32_t mask{}; // Enabled result lanes, excluding status.
    std::optional<uint64_t> byte_offset(const struct Graph&, uint32_t lane) const;
    bool operator==(const Read&) const = default;
};
struct Graph {
    std::vector<Node> nodes;
    std::vector<NodeId> children;
    std::vector<ValueType> types;
    std::vector<Instruction> instructions;
    std::vector<Block> blocks;
    std::vector<Edge> edges;
    std::vector<Read> reads;
    uint32_t index_bits{};         // Address-space-zero GEP index width.
    std::vector<Site> definitions; // Per table element. UINT32_MAX for a constant initializer.
    std::vector<NodeId> stores;    // In static site order. Use the node's block guard.
    std::vector<Write> writes;
    std::vector<Discard> discards;
    std::vector<Output> outputs;
    NodeId discarded = NodeId::none;

    const Node& operator[](NodeId id) const { return nodes.at(uint32_t(id)); }
    std::span<const NodeId> operands(NodeId) const;
    const Output* output(Component) const;
    // Follow explicit children and, by default, instruction execution guards.
    Slice slice(NodeId root, bool execution = true) const;
    Slice slice(const Output&) const;           // Value, write and visible coverage together.
    std::vector<std::vector<Use>> uses() const; // Reverse index of ordered children.
    bool operator==(const Graph&) const = default;
};
} // namespace unweave::shader
