#include "trace.hpp"
#include <algorithm>
#include <llvm/Analysis/SimplifyQuery.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/ConstantRange.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Operator.h>

namespace unweave::shader {
using llvm::Value;

// Only exact, nonescaping private arrays of four-byte scalars. Check every
// use, including constant GEPs, before forwarding any definition.
NodeId Trace::table(Value* base, llvm::ArrayType* array, llvm::LoadInst& load) {
    auto count = array->getNumElements();
    auto* ty = array->getElementType();
    auto* global = llvm::dyn_cast<llvm::GlobalVariable>(base);
    auto* init = global && global->isConstant() && global->hasInitializer()
                     ? global->getInitializer()
                     : nullptr;
    llvm::SmallVector<llvm::StoreInst*> stores(count, nullptr);
    llvm::SmallVector<llvm::Instruction*> accesses;
    llvm::StoreInst* latest = nullptr;
    bool snapshot = true;
    auto check = [&](Value* address, llvm::ConstantInt* index) {
        for (auto* u : address->users()) {
            if (address == base && llvm::isa<llvm::GEPOperator>(u))
                continue;
            auto* inst = llvm::dyn_cast<llvm::Instruction>(u);
            if (!inst || !block_ids.contains(inst->getParent()))
                return false;
            accesses.push_back(inst);
            if (auto* read = llvm::dyn_cast<llvm::LoadInst>(inst)) {
                if (!read->isSimple() || read->getType() != ty)
                    return false;
                continue;
            }
            auto* write = llvm::dyn_cast<llvm::StoreInst>(inst);
            if (!write || !write->isSimple() || write->getValueOperand()->getType() != ty || init)
                return false;
            if (!index || index->getZExtValue() >= count ||
                g.blocks[block_ids.at(inst->getParent())].cycle != Block::Cycle::none ||
                !dom.dominates(write, &load)) {
                snapshot = false;
                continue;
            }
            auto& last = stores[index->getZExtValue()];
            if (!last || dom.dominates(last, write))
                last = write;
            if (!latest || dom.dominates(latest, write))
                latest = write;
        }
        return true;
    };
    if (!check(base, llvm::ConstantInt::get(llvm::Type::getInt32Ty(entry.getContext()), 0)))
        return NodeId::none;
    for (auto* u : base->users()) {
        auto* address = llvm::dyn_cast<llvm::GEPOperator>(u);
        if (!address)
            continue;
        if (address->getSourceElementType() != array || address->getNumIndices() != 2 ||
            !llvm::isa<llvm::ConstantInt>(address->getOperand(1)) ||
            !llvm::cast<llvm::ConstantInt>(address->getOperand(1))->isZero() ||
            !address->getOperand(2)->getType()->isIntegerTy(32) ||
            !check(address, llvm::dyn_cast<llvm::ConstantInt>(address->getOperand(2))))
            return NodeId::none;
    }
    // Fixed dominators of a common load form a chain. Its last store
    // must also precede every other read, regardless of block layout.
    if (snapshot && (init || !std::ranges::contains(stores, nullptr)) &&
        (!latest || std::ranges::all_of(accesses, [&](auto* a) {
            return !llvm::isa<llvm::LoadInst>(a) || dom.dominates(latest, a);
        }))) {
        Args elements;
        for (unsigned i = 0; i < count; ++i) {
            auto* element = stores[i] ? stores[i]->getValueOperand() : init->getAggregateElement(i);
            if (!element)
                return NodeId::none;
            elements.push_back(value(element));
        }
        require(g.definitions.size() + count <= UINT32_MAX, "Too many table elements");
        auto first = uint32_t(g.definitions.size());
        for (auto* store : stores)
            g.definitions.push_back(store ? sites.at(store) : UINT32_MAX);
        return add({.kind = Kind::table, .type = type(array), .index = first}, elements);
    }

    // Bound the product of lanes and possible state transitions. Mutable
    // globals require an independent lifetime proof.
    if (global || count * (g.edges.size() + accesses.size()) > 65536)
        return NodeId::none;
    auto site = [&](auto* inst) { return sites.at(inst); };
    std::ranges::sort(accesses, {}, site);
    Args initial(count, value(llvm::UndefValue::get(ty)));
    Node version{.kind = Kind::table, .type = type(array), .index = UINT32_MAX};
    auto object = add(version, initial);
    auto modified = [&](uint32_t loop) {
        return std::ranges::any_of(accesses, [&](auto* a) {
            return llvm::isa<llvm::StoreInst>(a) &&
                   g.blocks[block_ids.at(a->getParent())].loop == loop;
        });
    };
    auto transfer = [&](uint32_t block, Args& state) {
        auto it = std::ranges::lower_bound(accesses, g.blocks[block].first, {}, site);
        for (; it != accesses.end() && (*it)->getParent() == blocks[block]; ++it) {
            if (auto* read = llvm::dyn_cast<llvm::LoadInst>(*it)) {
                auto* gep = llvm::dyn_cast<llvm::GEPOperator>(read->getPointerOperand());
                auto* index = gep ? llvm::dyn_cast<llvm::ConstantInt>(gep->getOperand(2)) : nullptr;
                if (!gep || (index && index->getZExtValue() < count))
                    reaching[read] = state[index ? index->getZExtValue() : 0];
                else
                    reaching[read] = add(version, state);
                continue;
            }
            auto& write = *llvm::cast<llvm::StoreInst>(*it);
            Node n{.kind = Kind::definition,
                   .type = type(ty),
                   .site = site(&write),
                   .block = block,
                   .index = uint32_t(object)};
            Args args{value(write.getValueOperand())};
            address(write, write.getPointerOperand(), n, args);
            auto id = add(n, args);
            if (n.lane != UINT32_MAX)
                state[n.lane] = id;
            else
                for (uint32_t lane = 0; lane < count; ++lane)
                    state[lane] = add({.kind = Kind::update,
                                       .type = n.type,
                                       .site = n.site,
                                       .block = block,
                                       .lane = lane},
                                      {id, state[lane]});
        }
    };
    propagate(initial, modified, transfer, false);
    return object;
}

void Trace::address(llvm::Instruction& access, Value* ptr, Node& n, Args& args) {
    auto count = g[NodeId(n.index)].count;
    auto* gep = llvm::dyn_cast<llvm::GEPOperator>(ptr);
    n.inbounds = gep && gep->isInBounds();
    n.nusw = gep && gep->hasNoUnsignedSignedWrap();
    n.nuw = gep && gep->hasNoUnsignedWrap();
    auto* index = gep ? gep->getOperand(2) : nullptr;
    if (!index || llvm::isa<llvm::ConstantInt>(index)) {
        auto lane = index ? llvm::cast<llvm::ConstantInt>(index)->getZExtValue() : 0;
        if (lane < count) {
            n.lane = uint32_t(lane);
            return;
        }
        issue(n, "Private table index outside extent");
        n.requirements.conditions |= Requirements::invalid_access;
    }
    args.push_back(value(index));
    auto range = llvm::computeConstantRangeIncludingKnownBits(
        index, false, llvm::SimplifyQuery(entry.getDataLayout(), &access));
    if (!range.getUnsignedMax().ult(count)) {
        n.requirements.conditions |= Requirements::bounds;
        // An unflagged narrow GEP can wrap. A scaled i32 index fits in 34 bits.
        if (!range.isEmptySet() && range.getUnsignedMin().uge(count) &&
            (n.nusw || n.nuw || g.index_bits >= 34)) {
            n.requirements.conditions |= Requirements::invalid_access;
            issue(n, "Private table index outside extent");
        }
    }
}

bool Trace::lookup(llvm::LoadInst& load, Node& n, Args& args) {
    auto* ptr = load.getPointerOperand();
    auto* gep = llvm::dyn_cast<llvm::GEPOperator>(ptr);
    auto* base = gep ? gep->getPointerOperand() : ptr;
    auto* global = llvm::dyn_cast<llvm::GlobalVariable>(base);
    auto* slot = llvm::dyn_cast<llvm::AllocaInst>(base);
    auto* ty = load.getType();
    if (!load.isSimple() || load.getPointerAddressSpace() || g.index_bits < 32 ||
        (!ty->isFloatTy() && !ty->isIntegerTy(32)))
        return false;
    if (global ? (!global->hasLocalLinkage() || global->isExternallyInitialized())
               : (!slot || !slot->isStaticAlloca() || slot->isArrayAllocation()))
        return false;
    auto* array =
        llvm::dyn_cast<llvm::ArrayType>(global ? global->getValueType() : slot->getAllocatedType());
    if (!array || array->getElementType() != ty || !array->getNumElements() ||
        array->getNumElements() > 4096)
        return false;
    auto [it, fresh] = tables.try_emplace(base, NodeId::none);
    if (fresh)
        it->second = table(base, array, load);
    auto object = it->second;
    if (object == NodeId::none)
        return false;
    n.kind = Kind::lookup;
    n.index = uint32_t(object);
    args.push_back(object);
    address(load, ptr, n, args);
    if (g[object].index == UINT32_MAX)
        args[0] = reaching.at(&load);
    else if (n.lane != UINT32_MAX)
        args[0] = g.operands(object)[n.lane];
    return true;
}
} // namespace unweave::shader
