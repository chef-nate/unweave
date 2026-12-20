#pragma once
#include "decode.hpp"
#include <llvm/IR/Dominators.h>
#include <llvm/IR/Instructions.h>

namespace unweave::shader {
using Sites = llvm::DenseMap<llvm::Value*, Site>;

// Only the builder sees LLVM objects. A queued request owns its result ID
// before any of its operands are visited, including a phi's back edge.
class Trace {
    using Path = llvm::SmallVector<unsigned, 2>;
    using Args = llvm::SmallVector<NodeId, 6>;
    using Key = std::pair<llvm::Value*, Path>;
    llvm::Function& entry;
    llvm::DominatorTree dom;
    Program& p;
    Graph& g;
    std::span<const Component> selected;
    Sites sites;
    llvm::DenseMap<llvm::BasicBlock*, uint32_t> block_ids;
    std::vector<llvm::BasicBlock*> blocks;
    std::vector<llvm::SmallVector<uint32_t, 2>> incoming;
    std::vector<uint32_t> order, exits;
    Args effects, kills, positions;
    llvm::SmallVector<std::pair<llvm::Instruction*, NodeId>, 2> interruptions;
    llvm::DenseMap<llvm::Value*, NodeId> tables;
    llvm::DenseMap<llvm::LoadInst*, NodeId> reaching;
    NodeId table(llvm::Value*, llvm::ArrayType*, llvm::LoadInst&);
    void address(llvm::Instruction&, llvm::Value*, Node&, Args&);
    bool lookup(llvm::LoadInst&, Node&, Args&);
    llvm::DenseMap<Key, NodeId> ids;
    struct Request {
        llvm::Value* value;
        Path path;
        NodeId id;
    };
    llvm::SmallVector<Request> pending;
    llvm::DenseMap<llvm::Type*, uint32_t> types;
    llvm::DenseMap<uint32_t, NodeId> unused;
    NodeId yes, no;
    uint32_t boolean;

    uint32_t type(llvm::Type*);
    NodeId add(Node, llvm::ArrayRef<NodeId> args = {});
    void assign(NodeId, Node, llvm::ArrayRef<NodeId>);
    void issue(Node&, std::string, bool cross_invocation = false);
    NodeId unused_slot(llvm::Type*);
    NodeId value(llvm::Value*, llvm::ArrayRef<unsigned> path = {});
    void lower(Request);
    void instruction(llvm::Instruction*, Node&, llvm::ArrayRef<unsigned> path, Args&);
    NodeId vector_operand(llvm::Value*, llvm::ExtractElementInst*);
    void call(llvm::CallBase&, Node&, Args&);
    NodeId effect_guard(llvm::Instruction&);
    void operations();
    void shared_memory();
    NodeId uav_sources = NodeId::none;
    NodeId writers();
    void control();
    void outputs();
    Args propagate(const Args& initial, llvm::function_ref<bool(uint32_t)> modified,
                   llvm::function_ref<void(uint32_t, Args&)> transfer, bool merge_returns);
    void read(llvm::CallBase&, uint32_t opcode);
    void bindings();
    llvm::Type* signature_type(const SignatureElement&) const;
    void signature(llvm::CallBase&, uint32_t opcode);
    NodeId guard(llvm::Instruction& inst) const {
        return g.blocks[block_ids.at(inst.getParent())].guard;
    }

  public:
    Trace(llvm::Function& entry, Program& program, std::span<const Component> selected);
};
} // namespace unweave::shader
