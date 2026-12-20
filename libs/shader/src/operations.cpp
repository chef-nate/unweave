#include "DxilConstants.h"
#include "trace.hpp"
#include <algorithm>
#include <bit>
#include <llvm/Analysis/CFG.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Operator.h>

namespace unweave::shader {
namespace {
namespace dx = hlsl::DXIL;
namespace operand = dx::OperandIndex;
using Op = dx::OpCode;
using ResourceKind = dx::ResourceKind;
using Address = Read::Address;
using Origin = Handle::Origin;
using llvm::CallBase;
using llvm::Value;

uint32_t constant(Value* v, unsigned bits) {
    auto* c = llvm::dyn_cast_if_present<llvm::ConstantInt>(v);
    require(c && c->getBitWidth() == bits, "Expected constant DXIL operand");
    return uint32_t(c->getZExtValue());
}

llvm::StructType* structure(llvm::Type* type, llvm::StringRef name, unsigned fields) {
    auto* s = llvm::dyn_cast<llvm::StructType>(type);
    require(s && s->hasName() && s->getName() == name && !s->isOpaque() &&
                s->getNumElements() == fields,
            "Invalid DXIL structure");
    return s;
}
void handle_type(llvm::Type* type) {
    require(structure(type, "dx.types.Handle", 1)->getElementType(0)->isPointerTy(),
            "Invalid handle type");
}

template <size_t N> std::array<uint32_t, N> aggregate(Value* v, llvm::StringRef name) {
    structure(v->getType(), name, N);
    auto* c = llvm::dyn_cast<llvm::Constant>(v);
    require(c, "Expected constant DXIL aggregate");
    std::array<uint32_t, N> fields;
    for (unsigned i = 0; i < N; ++i)
        fields[i] = constant(c->getAggregateElement(i), i == 3 ? 8 : 32);
    return fields;
}

Properties annotation(Value* v) {
    auto words = aggregate<2>(v, "dx.types.ResourceProperties");
    auto [flags, data] = words;
    Properties a{words,
                 flags & 255,
                 (flags >> 8) & 15,
                 bool(flags & 4096),
                 bool(flags & 8192),
                 bool(flags & 16384),
                 bool(flags & 32768),
                 bool(flags & 65536)};
    require(a.kind && a.kind < uint32_t(ResourceKind::NumEntries), "Unknown annotation kind");
    auto kind = ResourceKind(a.kind);
    if (dx::IsTyped(kind)) {
        a.component = data & 255;
        a.components = (data >> 8) & 255;
        a.samples = (data >> 16) & 255;
    } else if (kind == ResourceKind::CBuffer)
        a.bytes = data;
    else if (kind == ResourceKind::StructuredBuffer)
        a.stride = data;
    else if (kind == ResourceKind::FeedbackTexture2D ||
             kind == ResourceKind::FeedbackTexture2DArray)
        a.feedback = data;
    return a;
}

struct SampleOp {
    Op code;
    llvm::StringLiteral name;
    unsigned arguments;
    bool comparison = false;
};
constexpr SampleOp sample_ops[] = {{Op::TextureGather, "textureGather", 10},
                                   {Op::Sample, "sample", 11},
                                   {Op::SampleBias, "sampleBias", 12},
                                   {Op::SampleLevel, "sampleLevel", 11},
                                   {Op::SampleGrad, "sampleGrad", 17},
                                   {Op::SampleCmp, "sampleCmp", 12, true},
                                   {Op::SampleCmpLevelZero, "sampleCmpLevelZero", 11, true},
                                   {Op::SampleCmpLevel, "sampleCmpLevel", 12, true},
                                   {Op::SampleCmpGrad, "sampleCmpGrad", 18, true},
                                   {Op::SampleCmpBias, "sampleCmpBias", 13, true}};
void check_sample(CallBase& call, const SampleOp& op, llvm::StringRef suffix, Version model) {
    require(call.arg_size() == op.arguments, "Incorrect sample argument count");
    auto* result = structure(call.getType(), ("dx.types.ResRet." + suffix).str(), 5);
    auto* lane = result->getElementType(0);
    bool fp = (suffix == "f32" && lane->isFloatTy()) || (suffix == "f16" && lane->isHalfTy());
    bool integer =
        (suffix == "i32" && lane->isIntegerTy(32)) || (suffix == "i16" && lane->isIntegerTy(16));
    require((fp || (integer && !op.comparison && model.minor >= 7)) &&
                result->getElementType(4)->isIntegerTy(32),
            "Invalid sample overload");
    for (unsigned i = 1; i < 4; ++i)
        require(result->getElementType(i) == lane, "Inconsistent sample result lanes");
    for (unsigned i = 1; i < op.arguments; ++i) {
        auto* type = call.getArgOperand(i)->getType();
        if (i <= 2)
            handle_type(type);
        else
            require(i >= 7 && i < 10 ? type->isIntegerTy(32) : type->isFloatTy(),
                    "Invalid sample operand type");
    }
}

void precision(llvm::Instruction& inst, Site site, Program& p) {
    auto* md = inst.getMetadata("dx.precise");
    bool marked = false;
    if (md) {
        require(md->getNumOperands() == 1, "Invalid dx.precise");
        marked =
            constant(llvm::mdconst::dyn_extract_or_null<llvm::ConstantInt>(md->getOperand(0)), 32);
    }
    auto* op = llvm::dyn_cast<llvm::FPMathOperator>(&inst);
    if (!op && !md)
        return;
    auto f = op ? op->getFastMathFlags() : llvm::FastMathFlags{};
    // DxilModule::IsPrecise only infers precision for forms preserving these flags.
    bool precise = (p.flags & dx::kDisableMathRefactoring) || marked ||
                   (op && !f.any() && llvm::isa<llvm::BinaryOperator, llvm::FCmpInst>(inst));
    p.precision.push_back({site, marked, precise, f.allowReassoc(), f.noNaNs(), f.noInfs(),
                           f.noSignedZeros(), f.allowReciprocal(), f.allowContract(),
                           f.approxFunc()});
}

Handle creation(CallBase& call, Site site, Origin origin, const Sites& sites, Program& p) {
    Handle h{site, origin};
    unsigned index;
    auto arg = [&](unsigned i) { return call.getArgOperand(i); };
    handle_type(call.getType());
    require(call.arg_size() == (origin == Origin::range_id ? 5 : 4),
            "Invalid handle argument count");
    if (origin == Origin::resource_heap) {
        index = operand::kCreateHandleFromHeapHeapIndexOpIdx;
        if (constant(arg(operand::kCreateHandleFromHeapSamplerHeapOpIdx), 1))
            h.origin = Origin::sampler_heap;
    } else {
        auto locate = [&](auto matches) {
            auto it = std::ranges::find_if(p.resources, matches, &Resource::binding);
            require(it != p.resources.end(), "No matching declared resource range");
            h.resource = size_t(it - p.resources.begin());
        };
        if (origin == Origin::range_id) {
            auto category = constant(arg(operand::kCreateHandleResClassOpIdx), 8);
            auto id = constant(arg(operand::kCreateHandleResIDOpIdx), 32);
            locate([&](auto& b) { return uint32_t(b.category) == category && b.id == id; });
            index = operand::kCreateHandleResIndexOpIdx;
        } else {
            auto [lo, hi, space, category] = aggregate<4>(arg(1), "dx.types.ResBind");
            locate([&](auto& b) {
                return uint32_t(b.category) == category && b.space == space && b.lower == lo &&
                       b.upper() == hi;
            });
            index = operand::kCreateHandleFromBindingResIndexOpIdx;
        }
    }
    h.nonuniform = constant(arg(call.arg_size() - 1), 1);
    auto* v = arg(index);
    require(v->getType()->isIntegerTy(32), "Invalid descriptor index type");
    if (llvm::isa<llvm::ConstantInt>(v)) {
        h.index = constant(v, 32);
        if (h.resource) {
            auto& b = p.resources[*h.resource].binding;
            require(*h.index >= b.lower && *h.index <= b.upper(),
                    "Descriptor index outside register range");
            h.array_offset = *h.index - b.lower;
        }
    } else if (auto it = sites.find(v); it != sites.end())
        h.dynamic_index = it->second;

    return h;
}

llvm::StringRef suffix(llvm::Type* type) {
    if (type->isFloatTy())
        return "f32";
    if (type->isHalfTy())
        return "f16";
    if (type->isDoubleTy())
        return "f64";
    if (type->isIntegerTy(8))
        return "i8";
    if (type->isIntegerTy(16))
        return "i16";
    if (type->isIntegerTy(32))
        return "i32";
    if (type->isIntegerTy(64))
        return "i64";
    return {};
}
bool math(Op op) {
    return (op >= Op::DerivCoarseX && op <= Op::DerivFineY) || (op >= Op::FAbs && op <= Op::UMin) ||
           (op >= Op::FMad && op <= Op::UMad) || (op >= Op::Dot2 && op <= Op::Dot4);
}
bool check_math(CallBase& c, Op op) {
    if (!math(op) || c.arg_size() < 2)
        return false;
    auto* ty = c.getArgOperand(1)->getType();
    auto overload = suffix(ty);
    bool special = op >= Op::IsNaN && op <= Op::IsNormal;
    bool bits = op >= Op::Countbits && op <= Op::FirstbitSHi;
    bool integer = bits || op == Op::Bfrev || (op >= Op::IMax && op <= Op::UMin) ||
                   op == Op::IMad || op == Op::UMad;
    if (overload.empty() || overload == "i8" || integer != ty->isIntegerTy() ||
        (special ? !c.getType()->isIntegerTy(1)
         : bits  ? !c.getType()->isIntegerTy(32)
                 : ty != c.getType()))
        return false;
    if (op == Op::Fma && !ty->isDoubleTy())
        return false;
    if (ty->isDoubleTy() && op != Op::FAbs && op != Op::Saturate && op != Op::FMin &&
        op != Op::FMax && op != Op::FMad && op != Op::Fma)
        return false;
    llvm::StringRef name;
    unsigned count;
    if (op >= Op::DerivCoarseX && op <= Op::DerivFineY) {
        name = "unary";
        count = 2;
    } else if (op >= Op::Dot2) {
        name = op == Op::Dot2 ? "dot2" : op == Op::Dot3 ? "dot3" : "dot4";
        count = 5 + 2 * (unsigned(op) - unsigned(Op::Dot2));
    } else if (op >= Op::FMad) {
        name = "tertiary";
        count = 4;
    } else if (op >= Op::FMax) {
        name = "binary";
        count = 3;
    } else {
        name = special ? "isSpecialFloat" : bits ? "unaryBits" : "unary";
        count = 2;
    }
    if (c.arg_size() != count ||
        c.getCalledFunction()->getName() != ("dx.op." + name + "." + overload).str())
        return false;
    for (unsigned i = 1; i < count; ++i)
        if (c.getArgOperand(i)->getType() != ty)
            return false;
    return true;
}

// Keep the active set implicit in the invocation and visit. DXC uses
// unsuffixed waveAllOp and wavePrefixOp for the two predicate counts.
bool wave(CallBase& call, Op op) {
    auto* result = call.getType();
    auto check = [&](llvm::StringRef name, unsigned width, std::initializer_list<unsigned> params) {
        if (call.getCalledFunction()->getName() != ("dx.op." + name).str() ||
            (width && !result->isIntegerTy(width)) || call.arg_size() != params.size() + 1)
            return false;
        unsigned i = 1;
        for (auto bits : params) {
            auto* ty = call.getArgOperand(i++)->getType();
            if (bits ? !ty->isIntegerTy(bits) : !ty->isFloatTy())
                return false;
        }
        return true;
    };
    switch (op) {
    case Op::WaveIsFirstLane:
        return check("waveIsFirstLane", 1, {});
    case Op::WaveGetLaneIndex:
        return check("waveGetLaneIndex", 32, {});
    case Op::WaveGetLaneCount:
        return check("waveGetLaneCount", 32, {});
    case Op::WaveAnyTrue:
        return check("waveAnyTrue", 1, {1});
    case Op::WaveAllTrue:
        return check("waveAllTrue", 1, {1});
    case Op::WaveAllBitCount:
        return check("waveAllOp", 32, {1});
    case Op::WavePrefixBitCount:
        return check("wavePrefixOp", 32, {1});
    case Op::WaveActiveBallot:
        return check("waveActiveBallot", 0, {1}) &&
               llvm::all_of(structure(result, "dx.types.fouri32", 4)->elements(),
                            [](auto* t) { return t->isIntegerTy(32); });
    case Op::WaveReadLaneAt:
        return check("waveReadLaneAt.i32", 32, {32, 32});
    case Op::WaveReadLaneFirst:
        return check("waveReadLaneFirst.i32", 32, {32}) ||
               (result->isFloatTy() && check("waveReadLaneFirst.f32", 0, {0}));
    case Op::WaveActiveBit:
        return check("waveActiveBit.i32", 32, {32, 8}) &&
               constant(call.getArgOperand(2), 8) <= uint32_t(dx::WaveBitOpKind::Xor);
    case Op::WaveActiveOp:
    case Op::WavePrefixOp:
        return check(op == Op::WaveActiveOp ? "waveActiveOp.i32" : "wavePrefixOp.i32", 32,
                     {32, 8, 8}) &&
               constant(call.getArgOperand(2), 8) <= uint32_t(op == Op::WaveActiveOp
                                                                  ? dx::WaveOpKind::Max
                                                                  : dx::WaveOpKind::Product) &&
               constant(call.getArgOperand(3), 8) <= uint32_t(dx::SignedOpKind::Unsigned);
    default:
        return false;
    }
}

bool optional_slot(const Node& n, unsigned i, unsigned count) {
    if (n.kind == Kind::dxil && Op(n.dxil) == Op::GetDimensions)
        return i == 2;
    if (n.kind == Kind::atomic)
        return Op(n.dxil) == Op::AtomicBinOp ? i == 4 || i == 5 : i == 3 || i == 4;
    if (n.kind == Kind::store) {
        if (Op(n.dxil) == Op::TextureStore)
            return i == operand::kTextureStoreCoord2OpIdx;
        return i == operand::kBufferStoreCoord1OpIdx;
    }
    if (n.kind == Kind::input)
        return i == 4; // Vertex axis.
    if (n.kind == Kind::read) {
        if (Op(n.dxil) == Op::TextureLoad)
            return i > 3;
        return i == 3 && (Op(n.dxil) == Op::BufferLoad || Op(n.dxil) == Op::RawBufferLoad);
    }
    if (n.kind != Kind::sample || n.issue != UINT32_MAX || i < 4)
        return false;
    if (Op(n.dxil) == Op::TextureGather)
        return i < 9;
    if (i <= 9)
        return true; // Padded coordinates and offsets.
    switch (Op(n.dxil)) {
    case Op::SampleLevel:
    case Op::SampleCmpLevelZero:
    case Op::SampleCmpLevel:
        return false;
    case Op::SampleGrad:
        return i > 10;
    case Op::SampleCmpGrad:
        return i > 11;
    default:
        return i + 1 == count; // Optional clamp.
    }
}
} // namespace

llvm::Type* Trace::signature_type(const SignatureElement& element) const {
    using C = dx::ComponentType;
    auto& ctx = entry.getContext();
    switch (C(element.component)) {
    case C::F16:
        return llvm::Type::getHalfTy(ctx);
    case C::F32:
        return llvm::Type::getFloatTy(ctx);
    case C::F64:
        return llvm::Type::getDoubleTy(ctx);
    case C::I16:
    case C::U16:
        return llvm::Type::getInt16Ty(ctx);
    case C::I64:
    case C::U64:
        return llvm::Type::getInt64Ty(ctx);
    default:
        return llvm::Type::getInt32Ty(ctx); // Includes i1 signature semantics.
    }
}

void Trace::signature(CallBase& c, uint32_t opcode) {
    bool input = Op(opcode) == Op::LoadInput;
    require(c.arg_size() == 5 && c.getArgOperand(2)->getType()->isIntegerTy(32),
            "Invalid signature operation");
    auto id = constant(c.getArgOperand(1), 32);
    auto column = constant(c.getArgOperand(3), 8);
    auto& list = input ? p.inputs : p.outputs;
    auto it = std::ranges::find(list, id, &SignatureElement::id);
    require(it != list.end() && column < it->columns,
            "Missing signature element or invalid column");
    auto* row = c.getArgOperand(2);
    if (auto* r = llvm::dyn_cast<llvm::ConstantInt>(row))
        require(r->getZExtValue() < it->rows, "Signature row out of range");
    auto* last = c.getArgOperand(4);
    auto* ty = input ? c.getType() : last->getType();
    auto name = input ? "dx.op.loadInput." : "dx.op.storeOutput.";
    require(ty == signature_type(*it) &&
                c.getCalledFunction()->getName() == (name + suffix(ty)).str() &&
                (input ? last->getType()->isIntegerTy(32) : c.getType()->isVoidTy()),
            "Invalid signature overload");
    if (input) {
        auto node = value(&c);
        g.nodes[uint32_t(node)].kind = Kind::input;
        g.nodes[uint32_t(node)].index = id;
        if (p.geometry) {
            require(!llvm::isa<llvm::UndefValue>(last), "Missing input vertex");
            if (auto* v = llvm::dyn_cast<llvm::ConstantInt>(last))
                require(v->getZExtValue() < 3, "Invalid triangle vertex");
            else
                g.nodes[uint32_t(node)].requirements.conditions |= Requirements::bounds;
        }
    } else {
        auto* fixed = llvm::dyn_cast<llvm::ConstantInt>(row);
        if (!selected.empty() && !std::ranges::any_of(selected, [&](Component part) {
                return part.element == id && part.column == column &&
                       (!fixed || part.row == fixed->getZExtValue());
            }))
            return;
        g.writes.push_back({sites.at(&c), block_ids.at(c.getParent()), id, column, value(row),
                            value(last), guard(c)});
    }
}

void Trace::read(CallBase& c, uint32_t opcode) {
    auto op = Op(opcode);
    bool legacy = op == Op::CBufferLoadLegacy, linear = op == Op::CBufferLoad;
    bool texture = op == Op::TextureLoad, raw = op == Op::RawBufferLoad;
    llvm::StringRef name = legacy    ? "cbufferLoadLegacy"
                           : linear  ? "cbufferLoad"
                           : texture ? "textureLoad"
                           : raw     ? "rawBufferLoad"
                                     : "bufferLoad";
    unsigned count = legacy ? 3 : texture ? 9 : raw ? 6 : 4;
    require(c.arg_size() == count, "Invalid read argument count");
    handle_type(c.getArgOperand(1)->getType());
    for (unsigned i = 2; i < count; ++i)
        require(c.getArgOperand(i)->getType()->isIntegerTy(raw && i == 4 ? 8 : 32),
                "Invalid read address type");
    auto* ty = c.getType();
    if (!linear) {
        auto* result = llvm::dyn_cast<llvm::StructType>(ty);
        require(result && !result->isOpaque() && result->getNumElements(),
                "Expected aggregate load");
        ty = result->getElementType(0);
    }
    auto overload = suffix(ty);
    require(!overload.empty() && (linear || overload != "i8") &&
                (legacy || linear || raw || ty->getScalarSizeInBits() <= 32) &&
                c.getCalledFunction()->getName() == ("dx.op." + name + "." + overload).str(),
            "Invalid read overload");
    unsigned width = ty->getScalarSizeInBits() / 8;
    unsigned lanes = linear                                       ? 1
                     : legacy && width == 8                       ? 2
                     : legacy && width == 2 && !p.legacy_override ? 8
                                                                  : 4;
    if (!linear) {
        auto resultName = ((legacy ? "dx.types.CBufRet." : "dx.types.ResRet.") + overload +
                           (lanes == 8 ? ".8" : ""))
                              .str();
        auto* result = structure(c.getType(), resultName, lanes + !legacy);
        for (unsigned i = 0; i < lanes; ++i)
            require(result->getElementType(i) == ty, "Inconsistent read lane types");
        require(legacy || result->getElementType(lanes)->isIntegerTy(32), "Invalid status type");
    }
    auto id = value(&c);
    auto index = value(c.getArgOperand(2));
    Read r{id, sites.at(&c), Address::unresolved, index};
    r.width = width;
    r.lane_stride = legacy ? 16 / lanes : width;
    r.mask = (1u << lanes) - 1;
    if (raw) {
        r.mask = constant(c.getArgOperand(4), 8);
        require(r.mask && r.mask < 16, "Invalid raw buffer mask");
    }
    if (linear || raw)
        r.alignment = constant(c.getArgOperand(count - 1), 32);
    auto& node = g.nodes[uint32_t(id)];
    node.kind = Kind::read;
    node.index = uint32_t(g.reads.size());
    g.reads.push_back(r);
}

void Trace::operations() {
    auto unknown = [&](CallBase& call, bool effectful = false) {
        if (effectful || !call.onlyReadsMemory() || !call.doesNotThrow() || !call.willReturn()) {
            auto id = value(&call);
            Node effect{.kind = Kind::unknown_effect,
                        .type = boolean,
                        .site = sites.at(&call),
                        .block = block_ids.at(call.getParent())};
            issue(effect, "Unresolved call effects on writes or continuation");
            effects.push_back(add(effect, {guard(call), id}));
            interruptions.emplace_back(&call, effects.back());
            if (p.stage == Stage::pixel && !call.onlyReadsMemory()) {
                Node kill{.kind = Kind::unsupported, .type = boolean, .site = sites.at(&call)};
                issue(kill, "Unresolved discard effect");
                kills.push_back(
                    add({.kind = Kind::all, .type = boolean}, {guard(call), add(kill, {id})}));
            }
        }
    };
    for (auto& inst : llvm::instructions(entry)) {
        if (!block_ids.contains(inst.getParent()))
            continue;
        auto site = sites.at(&inst);
        precision(inst, site, p);
        auto* call = llvm::dyn_cast<CallBase>(&inst);
        if (!call)
            continue;
        auto* fn = call->getCalledFunction();
        if (!fn || !fn->getName().starts_with("dx.op.")) {
            if (!call->isDebugOrPseudoInst() &&
                (!fn || !fn->getName().starts_with("llvm.lifetime.")))
                unknown(*call);
            continue;
        }
        require(fn->isDeclaration() && !fn->isVarArg() && !call->arg_empty(),
                "Invalid DXIL operation");
        auto op = Op(constant(call->getArgOperand(operand::kOpcodeIdx), 32));
        auto [name, overload] = fn->getName().drop_front(6).split('.');
        if (op == Op::LegacyF16ToF32 || op == Op::LegacyF32ToF16 || name == "legacyF16ToF32" ||
            name == "legacyF32ToF16") {
            bool pack = op == Op::LegacyF32ToF16;
            require((pack || op == Op::LegacyF16ToF32) && call->arg_size() == 2 &&
                        fn->getName() == (pack ? "dx.op.legacyF32ToF16" : "dx.op.legacyF16ToF32") &&
                        (pack ? call->getType()->isIntegerTy(32) &&
                                    call->getArgOperand(1)->getType()->isFloatTy()
                              : call->getType()->isFloatTy() &&
                                    call->getArgOperand(1)->getType()->isIntegerTy(32)),
                    "Invalid legacy half conversion");
            auto id = value(call);
            g.nodes[uint32_t(id)].kind = Kind::dxil;
            continue;
        }
        if (op == Op::Texture2DMSGetSamplePosition || name == "texture2DMSGetSamplePosition") {
            require(op == Op::Texture2DMSGetSamplePosition &&
                        fn->getName() == "dx.op.texture2DMSGetSamplePosition" &&
                        call->arg_size() == 3 && call->getArgOperand(2)->getType()->isIntegerTy(32),
                    "Invalid multisample query");
            handle_type(call->getArgOperand(1)->getType());
            for (auto* field : structure(call->getType(), "dx.types.SamplePos", 2)->elements())
                require(field->isFloatTy(), "Invalid multisample result");
            auto id = value(call);
            g.nodes[uint32_t(id)].kind = Kind::dxil;
            positions.push_back(id);
            continue;
        }
        if (p.compute &&
            (name.starts_with("wave") || (op >= Op::WaveIsFirstLane && op <= Op::WavePrefixOp) ||
             op == Op::WaveAllBitCount || op == Op::WavePrefixBitCount)) {
            auto id = value(call);
            auto& n = g.nodes[uint32_t(id)];
            if (!wave(*call, op)) {
                issue(n, "Unsupported wave operation or overload");
                unknown(*call);
                continue;
            }
            n.kind = Kind::wave;
            n.requirements.inputs = Requirements::wave;
            if (op == Op::WaveReadLaneAt)
                n.requirements.conditions |= Requirements::convergence;
            continue;
        }
        if (p.compute && (op == Op::Barrier || name == "barrier")) {
            require(op == Op::Barrier && fn->getName() == "dx.op.barrier" &&
                        call->arg_size() == 2 && call->getType()->isVoidTy(),
                    "Invalid barrier");
            auto mode = constant(call->getArgOperand(1), 32);
            auto fence = uint32_t(dx::BarrierMode::TGSMFence);
            if (mode != fence && mode != (fence | uint32_t(dx::BarrierMode::SyncThreadGroup))) {
                unknown(*call, true);
                continue;
            }
            auto id = value(call);
            auto& n = g.nodes[uint32_t(id)];
            n.kind = Kind::barrier;
            n.type = boolean; // Completion of prior visits, vacuous when bypassed.
            if (mode != fence) {
                n.requirements.inputs = Requirements::group;
                n.requirements.conditions |= Requirements::convergence;
                interruptions.emplace_back(call, id);
                effects.push_back(id);
            }
            continue;
        }
        if (p.compute && (op == Op::AtomicBinOp || op == Op::AtomicCompareExchange ||
                          name == "atomicBinOp" || name == "atomicCompareExchange")) {
            bool bin = op == Op::AtomicBinOp;
            if ((bin ? name != "atomicBinOp"
                     : op != Op::AtomicCompareExchange || name != "atomicCompareExchange") ||
                overload != "i32" || call->arg_size() != 7 || !call->getType()->isIntegerTy(32)) {
                unknown(*call, true);
                continue;
            }
            handle_type(call->getArgOperand(1)->getType());
            for (unsigned i = 2; i < 7; ++i)
                require(call->getArgOperand(i)->getType()->isIntegerTy(32),
                        "Invalid atomic operand");
            if (bin)
                require(constant(call->getArgOperand(2), 32) <
                            uint32_t(dx::AtomicBinOpCode::Invalid),
                        "Invalid atomic operation");
            auto id = value(call);
            auto event = id;
            if (!call->use_empty()) {
                event = add(g[id]);
                g.nodes[uint32_t(id)].kind = Kind::previous;
                g.nodes[uint32_t(id)].index = uint32_t(event);
            } else
                g.nodes[uint32_t(id)].kind = Kind::atomic;
            Access access{event, site, Address::unresolved, NodeId::none};
            access.width = access.lane_stride = access.alignment = 4;
            access.mask = 1;
            g.stores.push_back(access);
            continue;
        }
        if (op == Op::EmitStream || op == Op::CutStream) {
            bool emit = op == Op::EmitStream;
            require(p.geometry &&
                        fn->getName() == (emit ? "dx.op.emitStream" : "dx.op.cutStream") &&
                        call->arg_size() == 2 && call->getType()->isVoidTy(),
                    "Invalid geometry event");
            auto stream = constant(call->getArgOperand(1), 8);
            require(stream < 4 && (p.geometry->streams & (1u << stream)),
                    "Inactive geometry stream");
            auto id = value(call);
            auto& n = g.nodes[uint32_t(id)];
            n.kind = emit ? Kind::emit : Kind::cut;
            n.index = uint32_t(g.streams.size());
            if (emit)
                n.requirements.conditions |= Requirements::bounds;
            g.streams.push_back({id, stream});
            continue;
        }
        if ((op >= Op::ThreadId && op <= Op::FlattenedThreadIdInGroup) || op == Op::GSInstanceID ||
            op == Op::PrimitiveID) {
            bool axis = op >= Op::ThreadId && op <= Op::ThreadIdInGroup;
            auto expected = op == Op::ThreadId                   ? "threadId"
                            : op == Op::GroupId                  ? "groupId"
                            : op == Op::ThreadIdInGroup          ? "threadIdInGroup"
                            : op == Op::FlattenedThreadIdInGroup ? "flattenedThreadIdInGroup"
                            : op == Op::PrimitiveID              ? "primitiveID"
                                                                 : "gsInstanceID";
            require((op == Op::GSInstanceID || op == Op::PrimitiveID ? bool(p.geometry)
                                                                     : bool(p.compute)) &&
                        name == expected && overload == "i32" && call->getType()->isIntegerTy(32) &&
                        call->arg_size() == 1 + axis &&
                        (!axis || constant(call->getArgOperand(1), 32) < 3),
                    "Invalid invocation identity");
            auto id = value(call);
            auto& n = g.nodes[uint32_t(id)];
            n.kind = Kind::invocation;
            n.requirements.inputs = Requirements::invocation;
            continue;
        }
        if (op == Op::TextureStore || op == Op::BufferStore || op == Op::RawBufferStore ||
            name == "textureStore" || name == "bufferStore" || name == "rawBufferStore") {
            bool texture = op == Op::TextureStore, raw = op == Op::RawBufferStore;
            require((texture ? name == "textureStore"
                     : raw   ? name == "rawBufferStore"
                             : op == Op::BufferStore && name == "bufferStore") &&
                        call->arg_size() == (texture || raw ? 10 : 9) &&
                        call->getType()->isVoidTy(),
                    "Invalid resource store");
            unsigned first =
                texture ? operand::kTextureStoreVal0OpIdx : operand::kBufferStoreVal0OpIdx;
            auto* ty = call->getArgOperand(first)->getType();
            if (overload != suffix(ty) ||
                !(ty->isIntegerTy(32) || ty->isFloatTy() || (texture && ty->isHalfTy())) ||
                !(p.compute || (p.stage == Stage::pixel && texture && ty->isIntegerTy(32)))) {
                unknown(*call, true);
                continue;
            }
            handle_type(call->getArgOperand(1)->getType());
            for (unsigned i = 2; i < first + 4; ++i)
                require(i < first ? call->getArgOperand(i)->getType()->isIntegerTy(32)
                                  : call->getArgOperand(i)->getType() == ty,
                        "Invalid resource store operand");
            auto mask = constant(call->getArgOperand(first + 4), 8);
            require(mask == 15 || (raw && (mask == 1 || mask == 3 || mask == 7)),
                    "Invalid resource store mask");
            auto id = value(call);
            g.nodes[uint32_t(id)].kind = Kind::store;
            Access access{id, site, Address::unresolved, NodeId::none};
            access.width = access.lane_stride = ty->getScalarSizeInBits() / 8;
            access.mask = mask;
            if (raw) {
                access.alignment = constant(call->getArgOperand(9), 32);
                require(std::has_single_bit(access.alignment), "Invalid raw store alignment");
            }
            g.stores.push_back(access);
            continue;
        }
        auto sample = std::ranges::find(sample_ops, name, &SampleOp::name);
        if (sample != std::end(sample_ops)) {
            auto& s = p.samples.emplace_back(site, uint32_t(op));
            s.node = value(call);
            auto& node = g.nodes[uint32_t(s.node)];
            node.kind = Kind::sample;
            node.index = uint32_t(p.samples.size() - 1);
            try {
                require(op == sample->code, "Sample opcode and callee disagree");
                check_sample(*call, *sample, overload, p.model);
                s.comparison = sample->comparison;
            } catch (const std::runtime_error& e) {
                issue(node, e.what());
            }
            continue;
        }
        if (op == Op::LoadInput || op == Op::StoreOutput) {
            signature(*call, uint32_t(op));
            continue;
        }
        if (op == Op::SampleIndex || op == Op::GetDimensions) {
            if (op == Op::SampleIndex)
                require(fn->getName() == "dx.op.sampleIndex.i32" && call->arg_size() == 1 &&
                            call->getType()->isIntegerTy(32) && p.stage == Stage::pixel,
                        "Invalid sample index");
            else {
                require(fn->getName() == "dx.op.getDimensions" && call->arg_size() == 3 &&
                            call->getArgOperand(2)->getType()->isIntegerTy(32),
                        "Invalid dimension query");
                handle_type(call->getArgOperand(1)->getType());
                for (auto* field : structure(call->getType(), "dx.types.Dimensions", 4)->elements())
                    require(field->isIntegerTy(32), "Invalid dimension result");
            }
            auto id = value(call);
            g.nodes[uint32_t(id)].kind = Kind::dxil;
            continue;
        }
        if (op == Op::Discard) {
            require(fn->getName() == "dx.op.discard" && call->arg_size() == 2 &&
                        call->getType()->isVoidTy() &&
                        call->getArgOperand(1)->getType()->isIntegerTy(1),
                    "Invalid discard operation");
            auto predicate = value(call->getArgOperand(1)), reach = guard(*call);
            g.discards.push_back({site, predicate, reach,
                                  add({.kind = Kind::occurred,
                                       .type = boolean,
                                       .site = site,
                                       .block = block_ids.at(call->getParent()),
                                       .index = uint32_t(g.discards.size())},
                                      {reach, predicate})});
            interruptions.emplace_back(call, g.discards.back().effective);
            continue;
        }
        if (op == Op::CBufferLoad || op == Op::CBufferLoadLegacy || op == Op::BufferLoad ||
            op == Op::RawBufferLoad || op == Op::TextureLoad) {
            try {
                read(*call, uint32_t(op));
            } catch (const std::runtime_error& e) {
                auto id = value(call);
                issue(g.nodes[uint32_t(id)], e.what());
            }
            continue;
        }
        auto matches = [&](Op expected, llvm::StringRef callee) {
            if (op != expected && name != callee)
                return false;
            require(op == expected && name == callee && overload.empty() &&
                        (expected == Op::CreateHandle || p.model.minor >= 6),
                    "Invalid DXIL handle operation");
            return true;
        };
        if (matches(Op::CreateHandle, "createHandle"))
            p.handles.push_back(creation(*call, site, Origin::range_id, sites, p));
        else if (matches(Op::CreateHandleFromBinding, "createHandleFromBinding"))
            p.handles.push_back(creation(*call, site, Origin::binding, sites, p));
        else if (matches(Op::CreateHandleFromHeap, "createHandleFromHeap"))
            p.handles.push_back(creation(*call, site, Origin::resource_heap, sites, p));
        else if (matches(Op::AnnotateHandle, "annotateHandle")) {
            require(call->arg_size() == 3, "Invalid annotateHandle argument count");
            handle_type(call->getType());
            handle_type(call->getArgOperand(1)->getType());
            Handle h{site, Origin::annotation};
            h.properties = annotation(call->getArgOperand(2));
            p.handles.push_back(h);
        } else {
            if (!math(op))
                unknown(*call);
            continue;
        }
        auto id = value(call);
        p.handles.back().node = id;
        g.nodes[uint32_t(id)].kind = Kind::handle;
        g.nodes[uint32_t(id)].index = uint32_t(p.handles.size() - 1);
    }
}

NodeId Trace::effect_guard(llvm::Instruction& c) {
    Args active{guard(c)};
    for (auto [site, id] : interruptions) {
        if (!llvm::isPotentiallyReachable(site, &c, nullptr, &dom))
            continue;
        active.push_back(
            g[id].kind == Kind::occurred ? add({.kind = Kind::negate, .type = boolean}, {id}) : id);
    }
    return active.size() == 1 ? active.front() : add({.kind = Kind::all, .type = boolean}, active);
}

void Trace::call(CallBase& c, Node& n, Args& args) {
    auto* fn = c.getCalledFunction();
    bool dxil = fn && fn->getName().starts_with("dx.op.");
    if (dxil)
        n.dxil = constant(c.getArgOperand(0), 32);
    if (n.kind == Kind::emit || n.kind == Kind::cut) {
        auto& event = g.streams.at(n.index);
        n.index = uint32_t(effect_guard(c));
        args.push_back(value(c.getArgOperand(1)));
        for (auto& o : event.components)
            args.append({o.value, o.written});
        return;
    }
    auto previous = n.kind == Kind::previous;
    auto event = NodeId(n.index);
    if (previous)
        n.kind = Kind::atomic;
    if (n.kind == Kind::atomic)
        n.requirements.inputs = Requirements::resource;
    if (n.kind == Kind::store || n.kind == Kind::atomic)
        n.index = uint32_t(effect_guard(c));
    if (n.kind == Kind::input) {
        n.requirements.inputs = Requirements::signature;
        if (!llvm::isa<llvm::ConstantInt>(c.getArgOperand(2)))
            n.requirements.conditions |= Requirements::bounds;
    }
    if (n.kind == Kind::sample || n.kind == Kind::read || n.kind == Kind::store ||
        n.kind == Kind::handle)
        n.requirements.inputs = Requirements::resource;
    if (n.kind == Kind::sample && (Op(n.dxil) == Op::Sample || Op(n.dxil) == Op::SampleBias ||
                                   Op(n.dxil) == Op::SampleCmp || Op(n.dxil) == Op::SampleCmpBias))
        n.requirements.inputs |= Requirements::neighbours;
    if (n.kind == Kind::dxil) {
        if (Op(n.dxil) == Op::Texture2DMSGetSamplePosition)
            n.requirements.inputs = Requirements::sample_pattern;
        else if (Op(n.dxil) == Op::SampleIndex)
            n.requirements.inputs = Requirements::sample_index;
    }
    if (n.kind == Kind::handle) {
        auto& h = p.handles[n.index];
        unsigned i = h.origin == Origin::range_id  ? operand::kCreateHandleResIndexOpIdx
                     : h.origin == Origin::binding ? operand::kCreateHandleFromBindingResIndexOpIdx
                                                   : 1;
        if (h.origin != Origin::annotation && !h.index && !h.dynamic_index)
            issue(n, "Unresolved descriptor index");
        if (h.dynamic_index)
            n.requirements.conditions |= Requirements::bounds;
        args.push_back(value(c.getArgOperand(i)));
        return;
    }
    for (unsigned i = dxil ? 1 : 0; i < c.arg_size(); ++i) {
        auto* arg = c.getArgOperand(i);
        if (n.kind == Kind::store && Op(n.dxil) == Op::RawBufferStore && i >= 4 && i < 8 &&
            !(constant(c.getArgOperand(8), 8) & (1u << (i - 4))))
            args.push_back(unused_slot(arg->getType()));
        else if (llvm::isa<llvm::UndefValue>(arg) && !llvm::isa<llvm::PoisonValue>(arg) &&
                 optional_slot(n, i, c.arg_size())) {
            args.push_back(unused_slot(arg->getType()));
        } else
            args.push_back(value(arg));
    }
    if (previous) {
        assign(event, n, args);
        n.kind = Kind::previous;
        n.index = uint32_t(event);
        issue(n, "Unresolved resource atomic order for previous value", true);
        args = {event, writers()};
        return;
    }
    if (n.kind == Kind::atomic || n.kind == Kind::wave || n.kind == Kind::barrier ||
        n.kind == Kind::dxil || n.kind == Kind::input || n.kind == Kind::sample ||
        n.kind == Kind::read || n.kind == Kind::store || n.kind == Kind::invocation)
        return;
    if (dxil && check_math(c, Op(n.dxil))) {
        if (Op(n.dxil) >= Op::DerivCoarseX && Op(n.dxil) <= Op::DerivFineY)
            n.requirements.inputs = Requirements::neighbours;
        n.kind = Kind::dxil;
        return;
    }
    n.kind = Kind::unsupported;
    std::string name = fn ? fn->getName().str() : "indirect";
    if (!fn)
        args.push_back(value(c.getCalledOperand()));
    issue(n, "Unsupported call " + name + (dxil ? " opcode " + std::to_string(n.dxil) : ""));
}
} // namespace unweave::shader
