#include "trace.hpp"
#include <algorithm>
#include <llvm/Analysis/Loads.h>
#include <llvm/Analysis/SimplifyQuery.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/ConstantRange.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Operator.h>

namespace unweave::shader {
using llvm::ArrayRef;
using llvm::Value;

Trace::Trace(llvm::Function& function, Program& program, std::span<const Component> selected)
    : entry(function), dom(entry), p(program), g(p.graph), selected(selected) {
    auto& context = entry.getContext();
    g.index_bits = entry.getDataLayout().getIndexSizeInBits(0);
    boolean = type(llvm::Type::getInt1Ty(context));
    yes = value(llvm::ConstantInt::getTrue(context));
    no = value(llvm::ConstantInt::getFalse(context));
    control();
    operations();
    outputs();
    while (!pending.empty())
        lower(pending.pop_back_val());
    bindings();
    // These large tables stop growing here and can outlive the entire import.
    g.nodes.shrink_to_fit();
    g.children.shrink_to_fit();
    p.precision.shrink_to_fit();
}

uint32_t Trace::type(llvm::Type* ty) {
    auto [it, fresh] = types.try_emplace(ty, g.types.size());
    if (fresh) {
        auto& result = g.types.emplace_back(type_name(ty));
        auto* elem = ty->getScalarType();
        if (elem->isIntegerTy())
            result.scalar = ValueType::Scalar::integer;
        else if (elem->isFloatTy() || elem->isHalfTy() || elem->isDoubleTy())
            result.scalar = ValueType::Scalar::floating;
        if (result.scalar != ValueType::Scalar::other) {
            result.bits = elem->getScalarSizeInBits();
            if (auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(ty))
                result.lanes = vector->getNumElements();
            else if (!ty->isVectorTy())
                result.lanes = 1;
        }
    }
    return it->second;
}

NodeId Trace::unused_slot(llvm::Type* ty) {
    auto index = type(ty);
    auto [it, fresh] = unused.try_emplace(index);
    if (fresh)
        it->second = add({.kind = Kind::unused, .type = index});
    return it->second;
}

void Trace::assign(NodeId id, Node node, ArrayRef<NodeId> args) {
    require(g.children.size() + args.size() <= UINT32_MAX, "Too many computation operands");
    switch (node.kind) {
    case Kind::undefined:
        node.requirements.conditions |= Requirements::undefined;
        break;
    case Kind::poison:
        node.requirements.conditions |= Requirements::poison;
        break;
    case Kind::unwritten:
        node.requirements.conditions |= Requirements::unwritten;
        break;
    default:
        break;
    }
    node.first = uint32_t(g.children.size());
    node.count = uint32_t(args.size());
    g.children.insert(g.children.end(), args.begin(), args.end());
    g.nodes[uint32_t(id)] = node;
}

NodeId Trace::add(Node node, ArrayRef<NodeId> args) {
    require(g.nodes.size() < UINT32_MAX, "Too many computation nodes");
    auto id = NodeId(g.nodes.size());
    g.nodes.emplace_back();
    assign(id, node, args);
    return id;
}

void Trace::issue(Node& n, std::string reason) {
    if (n.issue != UINT32_MAX)
        return;
    n.issue = uint32_t(p.issues.size());
    p.issues.push_back({n.site, std::move(reason)});
}

namespace {
llvm::Type* projected(llvm::Type* type, ArrayRef<unsigned> path) {
    for (auto lane : path) {
        if (auto* vector = llvm::dyn_cast<llvm::VectorType>(type))
            type = vector->getElementType();
        else if (auto* array = llvm::dyn_cast<llvm::ArrayType>(type))
            type = array->getElementType();
        else
            type = llvm::cast<llvm::StructType>(type)->getElementType(lane);
    }
    return type;
}
// Restrict forwarding to an exact scalar store to a native-layout stack slot.
// The LLVM query stops at potential clobbers and never changes the module.
Value* local_store(llvm::LoadInst& load) {
    auto* slot = llvm::dyn_cast<llvm::AllocaInst>(load.getPointerOperand());
    auto* ty = load.getType();
    if (!slot || !slot->isStaticAlloca() || slot->isArrayAllocation() || slot->getAddressSpace() ||
        !load.isSimple() || slot->getAllocatedType() != ty ||
        (!ty->isIntegerTy() && !ty->isFloatingPointTy()))
        return nullptr;
    auto start = load.getIterator();
    bool cse = false;
    auto* stored = llvm::FindAvailableLoadedValue(&load, load.getParent(), start, 0, nullptr, &cse);
    if (!stored || cse || stored->getType() != ty)
        return nullptr;
    auto* store = llvm::dyn_cast<llvm::StoreInst>(&*start);
    return store && store->isSimple() && store->getPointerOperand() == slot ? stored : nullptr;
}

bool lane_wise(const llvm::Instruction* inst) {
    if (!inst || !inst->getType()->isVectorTy())
        return false;
    if (auto* cast = llvm::dyn_cast<llvm::CastInst>(inst)) {
        auto* src = llvm::dyn_cast<llvm::VectorType>(cast->getSrcTy());
        return src && src->getElementCount() ==
                          llvm::cast<llvm::VectorType>(cast->getDestTy())->getElementCount();
    }
    return llvm::isa<llvm::BinaryOperator, llvm::CmpInst, llvm::UnaryOperator, llvm::FreezeInst,
                     llvm::InsertElementInst>(inst);
}
} // namespace

NodeId Trace::value(Value* v, ArrayRef<unsigned> projection) {
    Path path(projection);
    // Route component demands through pure packing operations. A producer
    // shared by multiple extracts has one ID for each distinct projection.
    for (;;) {
        if (auto* extract = llvm::dyn_cast<llvm::ExtractValueInst>(v)) {
            auto indices = extract->getIndices();
            path.insert(path.begin(), indices.begin(), indices.end());
            v = extract->getAggregateOperand();
        } else if (auto* extract = llvm::dyn_cast<llvm::ExtractElementInst>(v)) {
            auto* lane = llvm::dyn_cast<llvm::ConstantInt>(extract->getIndexOperand());
            auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(extract->getVectorOperandType());
            if (!lane || !vector || lane->getValue().uge(vector->getNumElements()))
                break;
            path.insert(path.begin(), unsigned(lane->getZExtValue()));
            v = extract->getVectorOperand();
        } else if (path.empty()) {
            break;
        } else if (auto* insert = llvm::dyn_cast<llvm::InsertValueInst>(v)) {
            auto indices = insert->getIndices();
            if (path.size() >= indices.size() &&
                ArrayRef(path).take_front(indices.size()) == indices) {
                path.erase(path.begin(), path.begin() + indices.size());
                v = insert->getInsertedValueOperand();
            } else if (path.size() < indices.size() &&
                       indices.take_front(path.size()) == ArrayRef(path))
                break;
            else
                v = insert->getAggregateOperand();
        } else if (auto* insert = llvm::dyn_cast<llvm::InsertElementInst>(v)) {
            auto* lane = llvm::dyn_cast<llvm::ConstantInt>(insert->getOperand(2));
            auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(insert->getType());
            if (!lane || !vector || lane->getValue().uge(vector->getNumElements()))
                break;
            if (lane->getZExtValue() == path.front()) {
                path.erase(path.begin());
                v = insert->getOperand(1);
            } else
                v = insert->getOperand(0);
        } else if (auto* shuffle = llvm::dyn_cast<llvm::ShuffleVectorInst>(v)) {
            auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(shuffle->getOperand(0)->getType());
            if (!vector)
                break;
            int lane = shuffle->getMaskValue(path.front());
            if (lane < 0) {
                v = llvm::PoisonValue::get(projected(v->getType(), path));
                path.clear();
            } else {
                v = shuffle->getOperand(unsigned(lane) / vector->getNumElements());
                path.front() = unsigned(lane) % vector->getNumElements();
            }
        } else if (auto* c = llvm::dyn_cast<llvm::Constant>(v)) {
            auto* field = c->getAggregateElement(path.front());
            if (!field)
                break;
            path.erase(path.begin());
            v = field;
        } else
            break;
    }
    auto [it, fresh] = ids.try_emplace(Key{v, path}, NodeId(g.nodes.size()));
    if (!fresh)
        return it->second;
    Node n{.type = type(projected(v->getType(), path))};
    if (auto* inst = llvm::dyn_cast<llvm::Instruction>(v)) {
        n.site = sites.at(v);
        n.block = block_ids.at(inst->getParent());
        auto flags = inst->getFastMathFlagsOrNone();
        if (flags.noNaNs() || flags.noInfs())
            n.requirements.conditions |= Requirements::arithmetic;
    }
    if (auto* c = llvm::dyn_cast<llvm::ConstantInt>(v); c && c->getBitWidth() <= 64)
        n.bits = c->getZExtValue();
    else if (auto* fp = llvm::dyn_cast<llvm::ConstantFP>(v);
             fp && fp->getType()->getScalarSizeInBits() <= 64)
        n.bits = fp->getValueAPF().bitcastToAPInt().getZExtValue();
    else if (llvm::isa<llvm::PoisonValue>(v))
        n.kind = Kind::poison;
    else if (llvm::isa<llvm::UndefValue>(v))
        n.kind = Kind::undefined;
    else {
        n.kind = Kind::unsupported; // Pending instructions must never look like constant zero.
        pending.push_back({v, std::move(path), it->second});
    }
    return add(n);
}

void Trace::lower(Request job) {
    auto [v, path, id] = std::move(job);
    auto n = g[id];
    Args args;
    auto* inst = llvm::dyn_cast<llvm::Instruction>(v);
    if (!path.empty() && inst && inst->getType()->isVectorTy())
        n.lane = path.front();
    if (auto* phi = llvm::dyn_cast<llvm::PHINode>(v)) {
        n.kind = Kind::phi;
        for (auto edge : incoming[n.block]) {
            auto& e = g.edges[edge];
            args.push_back(e.guard);
            args.push_back(value(phi->getIncomingValueForBlock(blocks[e.from]), path));
        }
    } else if (auto* select = llvm::dyn_cast<llvm::SelectInst>(v)) {
        n.kind = Kind::select;
        auto* cond = select->getCondition();
        args.push_back(
            value(cond, cond->getType()->isVectorTy() ? ArrayRef(path) : ArrayRef<unsigned>()));
        args.push_back(value(select->getTrueValue(), path));
        args.push_back(value(select->getFalseValue(), path));
    } else if (!path.empty() && !lane_wise(inst)) {
        n.kind = Kind::projection;
        n.index = path.pop_back_val();
        auto base = value(v, path);
        args.push_back(base);
        if (g[base].kind == Kind::read && n.index < 4 &&
            !(g.reads[g[base].index].mask & (1u << n.index)))
            issue(n, "Read of masked buffer component");
    } else if (auto* c = llvm::dyn_cast<llvm::CallBase>(v)) {
        call(*c, n, args);
    } else if (inst) {
        instruction(inst, n, path, args);
    } else {
        n.kind = Kind::unsupported;
        issue(n, "Unresolved constant or external value");
    }
    assign(id, n, args);
}

void Trace::instruction(llvm::Instruction* inst, Node& n, ArrayRef<unsigned> path, Args& args) {
    n.kind = Kind::instruction;
    Instruction op{inst->getOpcodeName(), {}};
    if (auto* cmp = llvm::dyn_cast<llvm::CmpInst>(inst))
        op.predicate = llvm::CmpInst::getPredicateName(cmp->getPredicate()).str();
    if (auto* overflow = llvm::dyn_cast<llvm::OverflowingBinaryOperator>(inst)) {
        n.nuw = overflow->hasNoUnsignedWrap();
        n.nsw = overflow->hasNoSignedWrap();
    }
    if (auto* trunc = llvm::dyn_cast<llvm::TruncInst>(inst)) {
        n.nuw = trunc->hasNoUnsignedWrap();
        n.nsw = trunc->hasNoSignedWrap();
    }
    if (auto* bit_or = llvm::dyn_cast<llvm::PossiblyDisjointInst>(inst))
        n.disjoint = bit_or->isDisjoint();
    if (llvm::isa<llvm::PossiblyNonNegInst>(inst))
        n.nonnegative = inst->hasNonNeg();
    if (auto* cmp = llvm::dyn_cast<llvm::ICmpInst>(inst))
        n.same_sign = cmp->hasSameSign();
    if (auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(inst->getType()))
        op.lanes = vector->getNumElements();
    if (auto* exact = llvm::dyn_cast<llvm::PossiblyExactOperator>(inst))
        n.exact = exact->isExact();
    if (n.nuw || n.nsw || n.exact || n.disjoint || n.nonnegative || n.same_sign ||
        inst->isShift() || inst->isIntDivRem() ||
        llvm::isa<llvm::FPToSIInst, llvm::FPToUIInst>(inst))
        n.requirements.conditions |= Requirements::arithmetic;
    if (llvm::isa<llvm::ExtractElementInst, llvm::InsertElementInst>(inst))
        n.requirements.conditions |= Requirements::bounds;
    auto it = std::ranges::find(g.instructions, op);
    n.index = uint32_t(it - g.instructions.begin());
    if (it == g.instructions.end())
        g.instructions.push_back(std::move(op));
    if (auto* load = llvm::dyn_cast<llvm::LoadInst>(inst); load && lookup(*load, n, args))
        return;
    if (auto* load = llvm::dyn_cast<llvm::LoadInst>(inst); load && !p.legacy_override)
        if (auto* stored = local_store(*load)) {
            args.push_back(value(stored));
            return;
        }
    for (auto& operand : inst->operands()) {
        if (llvm::isa<llvm::BasicBlock>(operand))
            continue;
        // A dynamic extract or width-changing bitcast needs every possible
        // source lane, including constants and shuffled lanes.
        auto* vector = llvm::dyn_cast<llvm::FixedVectorType>(operand->getType());
        if (vector && path.empty() &&
            llvm::isa<llvm::ExtractElementInst, llvm::InsertElementInst, llvm::BitCastInst>(inst)) {
            args.push_back(vector_operand(operand, llvm::dyn_cast<llvm::ExtractElementInst>(inst)));
        } else
            args.push_back(vector ? value(operand, path) : value(operand));
    }
    if (!llvm::isa<llvm::BinaryOperator, llvm::CmpInst, llvm::CastInst, llvm::UnaryOperator,
                   llvm::FreezeInst, llvm::ExtractElementInst, llvm::InsertElementInst>(inst)) {
        issue(n, llvm::isa<llvm::LoadInst, llvm::GetElementPtrInst>(inst)
                     ? "Unresolved memory layout or reaching store"
                     : std::string("Unsupported instruction ") + inst->getOpcodeName());
    }
}

// DXC flattens dynamically indexed private data (notably ResolvedView)
// into scalar arrays. Accept a single initialized snapshot only. No inferred
// strides or byte offsets, including under the legacy layout override.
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
    if (fresh) {
        llvm::SmallVector<llvm::StoreInst*> stores(array->getNumElements(), nullptr);
        llvm::SmallVector<llvm::LoadInst*> reads;
        llvm::StoreInst* latest = nullptr;
        auto check = [&](Value* address, llvm::ConstantInt* index) {
            for (auto* u : address->users()) {
                if (address == base && llvm::isa<llvm::GEPOperator>(u))
                    continue;
                auto* inst = llvm::dyn_cast<llvm::Instruction>(u);
                if (!inst || inst->getFunction() != &entry)
                    return false;
                if (auto* read = llvm::dyn_cast<llvm::LoadInst>(inst)) {
                    if (!read->isSimple() || read->getType() != ty)
                        return false;
                    reads.push_back(read);
                    continue;
                }
                auto* write = llvm::dyn_cast<llvm::StoreInst>(inst);
                if (!write || !index || !write->isSimple() ||
                    write->getValueOperand()->getType() != ty ||
                    !block_ids.contains(write->getParent()) ||
                    g.blocks[block_ids.at(write->getParent())].cycle != Block::Cycle::none ||
                    !dom.dominates(write, &load) || index->getZExtValue() >= stores.size())
                    return false;
                auto& last = stores[index->getZExtValue()];
                // Dominators of this load form a chain, including instruction
                // order within a block. Module layout need not follow that chain.
                if (!last || dom.dominates(last, write))
                    last = write;
                if (!latest || dom.dominates(latest, write))
                    latest = write;
            }
            return true;
        };
        if (!check(base, llvm::ConstantInt::get(llvm::Type::getInt32Ty(entry.getContext()), 0)))
            return false;
        for (auto* u : base->users()) {
            auto* address = llvm::dyn_cast<llvm::GEPOperator>(u);
            if (!address)
                continue;
            if (address->getSourceElementType() != array || address->getNumIndices() != 2 ||
                !llvm::isa<llvm::ConstantInt>(address->getOperand(1)) ||
                !llvm::cast<llvm::ConstantInt>(address->getOperand(1))->isZero() ||
                !address->getOperand(2)->getType()->isIntegerTy(32) ||
                !check(address, llvm::dyn_cast<llvm::ConstantInt>(address->getOperand(2))))
                return false;
        }
        auto* init = global && global->isConstant() && global->hasInitializer()
                         ? global->getInitializer()
                         : nullptr;
        // One immutable snapshot is sufficient only if no read can see a
        // different version. The use walk rejected aliases and cyclic stores.
        if ((!init && std::ranges::contains(stores, nullptr)) ||
            (latest && (init || !std::ranges::all_of(reads, [&](auto* read) {
                            return dom.dominates(latest, read);
                        }))))
            return false;
        Args elements;
        for (unsigned i = 0; i < stores.size(); ++i) {
            auto* element = stores[i] ? stores[i]->getValueOperand() : init->getAggregateElement(i);
            if (!element)
                return false;
            elements.push_back(value(element));
        }
        require(g.definitions.size() + stores.size() <= UINT32_MAX, "Too many table elements");
        auto first = uint32_t(g.definitions.size());
        for (auto* store : stores)
            g.definitions.push_back(store ? sites.at(store) : UINT32_MAX);
        it->second = add({.kind = Kind::table, .type = type(array), .index = first}, elements);
    }
    auto table = it->second;
    if (table == NodeId::none)
        return false;
    n.kind = Kind::lookup;
    n.index = uint32_t(table);
    n.inbounds = gep && gep->isInBounds();
    n.nusw = gep && gep->hasNoUnsignedSignedWrap();
    n.nuw = gep && gep->hasNoUnsignedWrap();
    auto* index = gep ? gep->getOperand(2) : nullptr;
    if (!index || llvm::isa<llvm::ConstantInt>(index)) {
        auto lane = index ? llvm::cast<llvm::ConstantInt>(index)->getZExtValue() : 0;
        if (lane < array->getNumElements()) {
            n.lane = uint32_t(lane);
            args.push_back(g.operands(table)[lane]);
            return true;
        }
        // An unflagged narrow GEP can wrap. Do not infer a selected lane.
        issue(n, "Private table index outside extent");
        n.requirements.conditions |= Requirements::invalid_access;
    }
    args.push_back(table);
    args.push_back(value(index));
    auto range = llvm::computeConstantRangeIncludingKnownBits(
        index, false, llvm::SimplifyQuery(entry.getDataLayout(), &load));
    if (!range.getUnsignedMax().ult(array->getNumElements())) {
        n.requirements.conditions |= Requirements::bounds;
        // A scaled i32 subscript fits in 34 bits for either four-byte type.
        if (!range.isEmptySet() && range.getUnsignedMin().uge(array->getNumElements()) &&
            (n.nusw || n.nuw || g.index_bits >= 34)) {
            n.requirements.conditions |= Requirements::invalid_access;
            issue(n, "Private table index outside extent");
        }
    }
    return true;
}

NodeId Trace::vector_operand(Value* operand, llvm::ExtractElementInst* extract) {
    auto* vector = llvm::cast<llvm::FixedVectorType>(operand->getType());
    // Keep the runtime index intact. Unreachable lanes must not
    // bring unrelated operations into a component's slice.
    std::optional<llvm::ConstantRange> range;
    if (extract && !p.legacy_override)
        range = llvm::computeConstantRangeIncludingKnownBits(
            extract->getIndexOperand(), false, llvm::SimplifyQuery(entry.getDataLayout(), extract));
    Args lanes;
    for (unsigned i = 0; i < vector->getNumElements(); ++i) {
        bool possible = !range || (llvm::isUIntN(range->getBitWidth(), i) &&
                                   range->contains(llvm::APInt(range->getBitWidth(), i)));
        lanes.push_back(possible ? value(operand, {i}) : unused_slot(vector->getElementType()));
    }
    return add({.kind = Kind::vector, .type = type(vector)}, lanes);
}
} // namespace unweave::shader
