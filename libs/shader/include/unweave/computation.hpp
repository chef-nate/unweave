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
    bool cross_invocation{}; // Unknown writer, visibility or atomic order.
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
    table,      // Private scalar array in element order.
    lookup,     // Dynamic: table and i32 index. Fixed: only the selected value.
    definition, // Private store payload and i32 subscript.
    update,     // Indexed definition and previous value of this lane.
    select,
    phi,
    edge,
    visit, // One arrival on an incoming edge, identified by block index.
    unknown_effect,
    occurred, // Any visit with both guard and predicate true.
    all,
    any,
    negate,
    equal,
    unsupported,
    emit,
    cut,
    invocation,
    wave,          // Apply the original opcode over active lanes at this dynamic visit.
    atomic,        // Indivisible resource update. Operands omit the opcode.
    previous,      // Atomic event and candidate sources of the returned value.
    barrier,       // Mode operand. A group rendezvous also guards continuation.
    shared_load,   // Subscript and proven store or candidate sources.
    shared_store,  // Subscript and payload.
    shared_atomic, // LLVM atomicrmw add i32, seq_cst, system scope. Subscript and addend.
    sources        // Possible writes and fences, unordered. Initial state is implicit.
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
        neighbours = 16,
        invocation = 32,
        wave = 64,
        group = 128
    };
    enum Condition : uint8_t {
        undefined = 1,
        poison = 2,
        unwritten = 4,
        bounds = 8,
        termination = 16,
        arithmetic = 32,
        invalid_access = 64,
        convergence = 128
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
    // Store, atomic, emit or cut: execution guard NodeId, including earlier kills.
    // Shared access: sources NodeId. bits is the alignment in bytes.
    // Sources: bits is the TGSM element count (zero denotes UAV views).
    // Table: first definition site, or UINT32_MAX for mutable state.
    // Lookup or definition: object NodeId (the initial table for mutable storage).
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
    enum class Cycle : uint8_t { none, natural, irreducible } cycle{};
    bool returns{};
    uint32_t loop = UINT32_MAX; // Innermost supported Graph::loops index.
    // Exact header visits per entry if proved. Only set on a loop header.
    uint32_t trip_count{};
    bool operator==(const Block&) const = default;
};
struct Loop {
    // Entry, back and exit edges retain their original successor numbers in Graph::edges.
    uint32_t header, latch, exiting; // UINT32_MAX for multiple exiting blocks.
    uint32_t max_visits{};        // Zero if unknown, never a substitute for the actual exit test.
    uint32_t parent = UINT32_MAX; // UINT32_MAX for an outermost loop.
    bool operator==(const Loop&) const = default;
};
struct Event {
    Site site;
    uint32_t block;
    enum class Type {
        sample,
        read,
        store,
        lookup,
        definition,
        write,
        discard,
        unknown,
        emit,
        cut,
        wave,
        atomic,
        barrier,
        shared_load,
        shared_store,
        shared_atomic
    } type;
    uint32_t index; // Graph::writes or discards for those events, otherwise a NodeId.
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
struct StreamEvent {
    NodeId node;
    uint32_t stream;
    std::vector<Output> components; // Register snapshot just before emission.
    bool operator==(const StreamEvent&) const = default;
};
struct Access {
    enum class Address : uint8_t {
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
    uint32_t mask{};                                        // Enabled lanes, excluding status.
    std::optional<uint64_t> byte_offset(const struct Graph&, uint32_t lane) const;
    bool operator==(const Access&) const = default;
};
using Read = Access;
struct Graph {
    std::vector<Node> nodes;
    std::vector<NodeId> children;
    std::vector<ValueType> types;
    std::vector<Instruction> instructions;
    std::vector<Block> blocks;
    std::vector<Edge> edges;
    std::vector<Loop> loops;
    std::vector<Read> reads;
    uint32_t index_bits{};         // Address-space-zero GEP index width.
    std::vector<Site> definitions; // Per table element. UINT32_MAX for a constant initializer.
    std::vector<StreamEvent> streams;
    std::vector<Access> stores; // In static site order.
    std::vector<Write> writes;
    std::vector<Discard> discards;
    std::vector<Output> outputs;
    NodeId discarded = NodeId::none, returned = NodeId::none;
    static constexpr uint32_t entry = 0;

    const Node& operator[](NodeId id) const { return nodes.at(uint32_t(id)); }
    std::span<const NodeId> operands(NodeId) const;
    NodeId guard(NodeId id) const {
        auto& n = (*this)[id];
        if (n.kind == Kind::store || n.kind == Kind::atomic || n.kind == Kind::emit ||
            n.kind == Kind::cut)
            return NodeId(n.index);
        return n.block == UINT32_MAX ? NodeId::none : blocks.at(n.block).guard;
    }
    const Output* output(Component) const;
    // An exit edge leaves the loop if it contains the source but not the destination.
    bool in_loop(uint32_t block, uint32_t loop) const;
    // Ordered within each block. Follow edges for dynamic order, including repeated visits.
    std::vector<Event> events() const;
    // Follow explicit children and, by default, instruction execution guards.
    Slice slice(NodeId root, bool execution = true) const;
    Slice slice(const Output&) const; // Value, write and visible coverage together.
    // Same requirements as slice(output) in output order, without retaining slices.
    std::vector<Requirements> output_requirements() const;
    std::vector<std::vector<Use>> uses() const; // Reverse index of ordered children.
    bool operator==(const Graph&) const = default;
};
} // namespace unweave::shader
