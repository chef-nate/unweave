#include "DxilConstants.h"
#include "trace.hpp"
#include <llvm/IR/Constants.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Operator.h>
#include <llvm/IR/PatternMatch.h>

namespace unweave::shader {
namespace dx = hlsl::DXIL;
namespace {
// Prove that even another invocation of this same store cannot interfere.
// Only admit a closed object with one writer for the requested field in
// records indexed by the flattened thread ID. No dependence on wave layout.
llvm::StoreInst* local_writer(llvm::GlobalVariable& object, llvm::Value* subscript, uint64_t extent,
                              uint64_t threads) {
    using namespace llvm::PatternMatch;
    if (extent % threads)
        return nullptr;
    auto stride = extent / threads;
    auto field = [&](llvm::Value* address) -> std::optional<uint64_t> {
        uint64_t offset = 0, scale = 1;
        llvm::Value* part;
        if (match(address, m_c_Add(m_Value(part), m_ConstantInt(offset))))
            address = part;
        if (match(address, m_c_Mul(m_Value(part), m_ConstantInt(scale))))
            address = part;
        auto* call = llvm::dyn_cast<llvm::CallInst>(address);
        if (!call || !call->getCalledFunction() ||
            call->getCalledFunction()->getName() != "dx.op.flattenedThreadIdInGroup.i32" ||
            scale != stride || offset >= stride)
            return {};
        return offset;
    };
    auto slot = field(subscript);
    if (!slot)
        return nullptr;
    llvm::StoreInst* writer = nullptr;
    for (auto* u : object.users()) {
        auto* gep = llvm::dyn_cast<llvm::GEPOperator>(u);
        if (!gep || gep->getSourceElementType() != object.getValueType() ||
            gep->getNumIndices() != 2 || !match(gep->getOperand(1), m_Zero()) ||
            !gep->getOperand(2)->getType()->isIntegerTy(32))
            return nullptr;
        for (auto* use : gep->users()) {
            if (llvm::isa<llvm::LoadInst>(use))
                continue;
            auto* store = llvm::dyn_cast<llvm::StoreInst>(use);
            auto target = field(gep->getOperand(2));
            if (!store || !target || !store->isSimple() ||
                store->getValueOperand()->getType() !=
                    llvm::cast<llvm::ArrayType>(object.getValueType())->getElementType())
                return nullptr;
            if (target == slot) {
                if (writer)
                    return nullptr;
                writer = store;
            }
        }
    }
    return writer;
}
} // namespace

// Different descriptors may describe overlapping views. The consumer must
// narrow these candidates by bound storage, address, participation and order.
NodeId Trace::writers() {
    if (uav_sources == NodeId::none) {
        Args args;
        for (auto& access : g.stores)
            args.push_back(access.node);
        uav_sources = add({.kind = Kind::sources,
                           .requirements = {.inputs = Requirements::resource},
                           .type = type(llvm::Type::getVoidTy(entry.getContext()))},
                          args);
    }
    return uav_sources;
}

void Trace::shared_memory() {
    // DXC charges allocation bytes across all group-shared globals. Only
    // the supported scalar layouts are independent of the i8 import fix.
    uint64_t remaining = dx::kMaxTGSMSize;
    for (auto& object : entry.getParent()->globals()) {
        if (object.getAddressSpace() != dx::kTGSMAddrSpace)
            continue;
        auto* array = llvm::dyn_cast<llvm::ArrayType>(object.getValueType());
        auto* type = array ? array->getElementType() : object.getValueType();
        if (!type->isIntegerTy(32) && !type->isFloatTy() && !type->isHalfTy())
            continue;
        auto count = array ? array->getNumElements() : 1;
        auto bytes = entry.getDataLayout().getTypeAllocSize(type).getFixedValue();
        require(count <= remaining / bytes, "Compute shared memory exceeds byte limit");
        remaining -= count * bytes;
    }
    struct Object {
        NodeId sources;
        Args writes;
    };
    llvm::DenseMap<llvm::GlobalVariable*, unsigned> objects;
    llvm::SmallVector<Object, 4> groups;
    Args fences;
    llvm::DenseMap<llvm::StoreInst*, NodeId> stores;
    auto [x, y, z] = p.compute->threads;
    for (auto& inst : llvm::instructions(entry)) {
        if (!block_ids.contains(inst.getParent()))
            continue;
        if (auto* call = llvm::dyn_cast<llvm::CallBase>(&inst)) {
            if (auto* f = call->getCalledFunction(); f && f->getName() == "dx.op.barrier")
                fences.push_back(value(call));
            continue;
        }
        auto* load = llvm::dyn_cast<llvm::LoadInst>(&inst);
        auto* store = llvm::dyn_cast<llvm::StoreInst>(&inst);
        auto* rmw = llvm::dyn_cast<llvm::AtomicRMWInst>(&inst);
        auto* cas = llvm::dyn_cast<llvm::AtomicCmpXchgInst>(&inst);
        auto* ptr = rmw   ? rmw->getPointerOperand()
                    : cas ? cas->getPointerOperand()
                          : llvm::getLoadStorePointerOperand(&inst);
        if (!ptr || ptr->getType()->getPointerAddressSpace() != dx::kTGSMAddrSpace)
            continue;
        auto* gep = llvm::dyn_cast<llvm::GEPOperator>(ptr);
        auto* base = llvm::dyn_cast<llvm::GlobalVariable>(gep ? gep->getPointerOperand() : ptr);
        auto* ty = store ? store->getValueOperand()->getType() : inst.getType();
        auto* array = base ? llvm::dyn_cast<llvm::ArrayType>(base->getValueType()) : nullptr;
        auto extent = array ? array->getNumElements() : 1;
        // With opaque pointers, a direct access to the array base selects element zero.
        auto* index = llvm::ConstantInt::get(llvm::Type::getInt32Ty(entry.getContext()), 0);
        llvm::Value* subscript = index;
        bool shape =
            base && extent &&
            (!base->hasInitializer() || llvm::isa<llvm::UndefValue>(base->getInitializer())) &&
            (array ? array->getElementType() : base->getValueType()) == ty &&
            (ty->isIntegerTy(32) || ty->isFloatTy() || ty->isHalfTy());
        if (gep) {
            shape &= array && gep->getSourceElementType() == array && gep->getNumIndices() == 2 &&
                     llvm::isa<llvm::ConstantInt>(gep->getOperand(1)) &&
                     llvm::cast<llvm::ConstantInt>(gep->getOperand(1))->isZero() &&
                     gep->getOperand(2)->getType()->isIntegerTy(32);
            if (shape)
                subscript = gep->getOperand(2);
        }
        // The only observed shared atomic is LLVM atomicrmw add i32,
        // sequentially consistent with the default synchronization scope.
        if (!shape || (store && !store->isSimple()) || (load && !load->isSimple()) ||
            (rmw && (rmw->isVolatile() || !ty->isIntegerTy(32) ||
                     rmw->getOperation() != llvm::AtomicRMWInst::Add ||
                     rmw->getOrdering() != llvm::AtomicOrdering::SequentiallyConsistent ||
                     rmw->getSyncScopeID() != llvm::SyncScope::System))) {
            Node unknown{.kind = Kind::unknown_effect,
                         .type = boolean,
                         .site = sites.at(&inst),
                         .block = block_ids.at(inst.getParent())};
            issue(unknown, "Unsupported shared access or memory ordering");
            auto id = add(unknown, {guard(inst), value(&inst)});
            effects.push_back(id);
            interruptions.emplace_back(&inst, id);
            continue;
        }
        auto [it, fresh] = objects.try_emplace(base, groups.size());
        if (fresh) {
            auto src = add({.kind = Kind::sources,
                            .requirements = {.inputs = Requirements::group,
                                             .conditions = Requirements::undefined},
                            .type = type(base->getValueType()),
                            .bits = extent});
            groups.push_back({src});
        }
        auto& group = groups[it->second];
        auto alignment = rmw ? rmw->getAlign() : llvm::getLoadStoreAlignment(&inst);
        Node n{.kind = load    ? Kind::shared_load
                       : store ? Kind::shared_store
                               : Kind::shared_atomic,
               .nuw = gep && gep->hasNoUnsignedWrap(),
               .inbounds = gep && gep->isInBounds(),
               .nusw = gep && gep->hasNoUnsignedSignedWrap(),
               .requirements = {.inputs = Requirements::group},
               .type = type(ty),
               .site = sites.at(&inst),
               .block = block_ids.at(inst.getParent()),
               .index = uint32_t(group.sources),
               .bits = alignment.value()};
        if (auto* fixed = llvm::dyn_cast<llvm::ConstantInt>(subscript)) {
            if (fixed->getZExtValue() >= extent) {
                n.requirements.conditions = Requirements::invalid_access;
                issue(n, "Shared index outside extent");
            }
        } else
            n.requirements.conditions = Requirements::bounds;
        auto address = value(subscript);
        if (load) {
            auto source = group.sources;
            if (array && interruptions.empty() &&
                n.requirements.conditions == Requirements::bounds) {
                auto* writer = local_writer(*base, subscript, extent, x * y * z);
                if (writer && stores.contains(writer) && dom.dominates(writer, load) &&
                    g.blocks[block_ids.at(writer->getParent())].cycle == Block::Cycle::none)
                    source = stores.at(writer);
            }
            if (source == group.sources)
                issue(n, "Unresolved shared read visibility", true);
            assign(value(load), n, {address, source});
        } else {
            auto payload = value(store ? store->getValueOperand() : rmw->getValOperand());
            auto id = add(n, {address, payload});
            group.writes.push_back(id);
            if (store)
                stores.try_emplace(store, id);
            if (rmw && !rmw->use_empty()) {
                auto old = value(rmw);
                auto previous = g[old];
                previous.kind = Kind::previous;
                previous.index = uint32_t(id);
                issue(previous, "Unresolved shared atomic order for previous value", true);
                assign(old, previous, {id, group.sources});
            }
        }
    }
    // Share one candidate list per group object, including back edges
    // through reads. No ordering is implied by the static instruction order.
    for (auto& group : groups) {
        group.writes.append(fences);
        assign(group.sources, g[group.sources], group.writes);
    }
}
} // namespace unweave::shader
