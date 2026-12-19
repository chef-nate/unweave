#include "DxilConstants.h"
#include "trace.hpp"
#include <algorithm>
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
constexpr SampleOp sample_ops[] = {{Op::Sample, "sample", 11},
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

void check_annotation(const Program& p, const Handle& h) {
    const auto& a = *h.properties;
    if (!h.resource) {
        if (h.source) {
            auto origin = p.handles[*h.source].origin;
            require((origin == Origin::sampler_heap) == (a.kind == uint32_t(ResourceKind::Sampler)),
                    "Annotation disagrees with descriptor heap");
        }
        return;
    }
    auto& r = p.resources[*h.resource];
    require(r.binding.kind == a.kind && (r.binding.category == ResourceClass::uav) == a.uav &&
                (!a.stride || !r.stride || a.stride == r.stride) &&
                (!a.bytes || !r.bytes || a.bytes == r.bytes) &&
                (!a.component || !r.component || a.component == r.component),
            "Handle annotation disagrees with declaration");
}

void check_binding(const Program& p, const Sample& sample, bool sampler, CallBase& call,
                   bool comparison) {
    auto index = sampler ? sample.sampler : sample.texture;
    if (!index)
        return;
    auto& h = p.handles[*index];
    require(h.origin != (sampler ? Origin::resource_heap : Origin::sampler_heap),
            "Wrong sample descriptor heap");
    const Resource* r = h.resource ? &p.resources[*h.resource] : nullptr;
    if (r)
        require(r->binding.category == (sampler ? ResourceClass::sampler : ResourceClass::srv),
                "Wrong sample resource class");
    if (sampler) {
        if (r)
            require(r->sampler_kind == uint32_t(comparison), "Wrong sampler comparison mode");
        if (h.properties)
            require(h.properties->kind == uint32_t(ResourceKind::Sampler) &&
                        h.properties->comparison_or_counter == comparison,
                    "Invalid sampler annotation");
        return;
    }
    if (!r && !h.properties)
        return;
    ResourceKind kind = ResourceKind(r ? r->binding.kind : h.properties->kind);
    require(dx::IsAnyTexture(kind) && kind != ResourceKind::Texture2DMS &&
                kind != ResourceKind::Texture2DMSArray &&
                !(kind == ResourceKind::Texture3D && comparison),
            "Invalid sampled texture kind");
    unsigned coords = kind == ResourceKind::Texture1D || kind == ResourceKind::Texture1DArray   ? 1
                      : kind == ResourceKind::Texture2D || kind == ResourceKind::Texture2DArray ? 2
                                                                                                : 3;
    unsigned offsets = dx::IsAnyTextureCube(kind) ? 0 : coords;
    if (dx::IsAnyArrayTexture(kind))
        ++coords;
    for (unsigned i = 0; i < 4; ++i)
        require(llvm::isa<llvm::UndefValue>(
                    call.getArgOperand(operand::kTextureSampleCoord0OpIdx + i)) == (i >= coords),
                "Sample coordinates disagree with texture dimension");
    bool has_offsets =
        !llvm::isa<llvm::UndefValue>(call.getArgOperand(operand::kTextureSampleOffset0OpIdx));
    for (unsigned i = 0; i < 3; ++i) {
        auto* v = call.getArgOperand(operand::kTextureSampleOffset0OpIdx + i);
        require(llvm::isa<llvm::UndefValue>(v) == (!has_offsets || i >= offsets),
                "Sample offsets disagree with texture dimension");
        if (has_offsets && i < offsets && p.model.minor < 7) {
            int32_t offset = int32_t(constant(v, 32));
            require(offset >= -8 && offset <= 7, "Sample offset out of range");
        }
    }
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
    return (op >= Op::FAbs && op <= Op::UMin) || (op >= Op::FMad && op <= Op::UMad) ||
           (op >= Op::Dot2 && op <= Op::Dot4);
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
    if (op >= Op::Dot2) {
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

bool optional_slot(const Graph& graph, const Node& n, unsigned i, unsigned count) {
    if (n.kind == Kind::input)
        return i == 4; // Vertex axis.
    if (n.kind == Kind::read) {
        if (Op(n.dxil) == Op::TextureLoad)
            return i > 3;
        return i == 3 && graph.reads[n.index].address != Address::structured;
    }
    if (n.kind != Kind::sample || n.issue != UINT32_MAX || i < 4)
        return false;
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

void Trace::read(CallBase& c, uint32_t opcode, const Handle* h) {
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
    auto* resource = h && h->resource ? &p.resources[*h->resource] : nullptr;
    auto* props = h && h->properties ? &*h->properties : nullptr;
    auto kind = ResourceKind(resource ? resource->binding.kind : props ? props->kind : 0);
    if (legacy || linear) {
        require(!resource || resource->binding.category == ResourceClass::cbuffer,
                "Expected cbuffer handle");
        r.address = legacy ? Address::legacy_row : Address::linear_bytes;
        r.stride = legacy ? 16 : 1;
    } else if (texture) {
        require(kind == ResourceKind::Invalid || dx::IsAnyTexture(kind), "Expected texture handle");
        r.address = Address::texel;
    } else if (!raw && kind == ResourceKind::TypedBuffer)
        r.address = Address::typed_element;
    else if (kind == ResourceKind::RawBuffer) {
        r.address = Address::raw_bytes;
        r.stride = 1;
    } else if (kind == ResourceKind::StructuredBuffer) {
        r.address = Address::structured;
        r.stride = props ? props->stride.value_or(0) : resource->stride.value_or(0);
        r.offset = value(c.getArgOperand(3));
    }
    auto& node = g.nodes[uint32_t(id)];
    node.kind = Kind::read;
    node.index = uint32_t(g.reads.size());
    if (r.address == Address::unresolved || (r.address == Address::structured && !r.stride))
        issue(node, "Unknown buffer addressing or structure stride");
    if ((resource && resource->binding.category == ResourceClass::uav) || (props && props->uav))
        issue(node, "Unresolved UAV memory effects");
    g.reads.push_back(r);
}

void Trace::operations() {
    llvm::DenseMap<Value*, size_t> handles;
    llvm::SmallVector<CallBase*> annotations, reads;
    struct PendingSample {
        CallBase* call;
        const SampleOp& op;
    };
    llvm::SmallVector<PendingSample> samples;
    auto unknown = [&](CallBase& call) {
        if (!call.onlyReadsMemory() || !call.doesNotThrow() || !call.willReturn()) {
            auto id = value(&call);
            Node effect{.kind = Kind::unsupported, .type = boolean, .site = sites.at(&call)};
            issue(effect, "Unresolved call effects on writes or continuation");
            effects.push_back(add(effect, {guard(call), id}));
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
        auto sample = std::ranges::find(sample_ops, name, &SampleOp::name);
        if (sample != std::end(sample_ops)) {
            samples.push_back({call, *sample});
            continue;
        }
        if (op == Op::LoadInput || op == Op::StoreOutput) {
            signature(*call, uint32_t(op));
            continue;
        }
        if (op == Op::Discard) {
            require(fn->getName() == "dx.op.discard" && call->arg_size() == 2 &&
                        call->getType()->isVoidTy() &&
                        call->getArgOperand(1)->getType()->isIntegerTy(1),
                    "Invalid discard operation");
            auto predicate = value(call->getArgOperand(1)), reach = guard(*call);
            g.discards.push_back(
                {site, predicate, reach,
                 add({.kind = Kind::all, .type = boolean, .site = site}, {reach, predicate})});
            continue;
        }
        if (op == Op::CBufferLoad || op == Op::CBufferLoadLegacy || op == Op::BufferLoad ||
            op == Op::RawBufferLoad || op == Op::TextureLoad) {
            reads.push_back(call);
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
            annotations.push_back(call);
        } else {
            if (!math(op))
                unknown(*call);
            continue;
        }
        auto id = value(call);
        p.handles.back().node = id;
        handles[call] = p.handles.size() - 1;
        g.nodes[uint32_t(id)].kind = Kind::handle;
        g.nodes[uint32_t(id)].index = uint32_t(handles[call]);
    }
    // A dominating definition may occur later in physical block order.
    // Selects and phis remain ordered choices in the operand graph.
    auto lookup = [&](CallBase* call, unsigned operand) -> std::optional<size_t> {
        auto it = handles.find(call->getArgOperand(operand));
        if (it != handles.end())
            return it->second;
        return {};
    };
    for (auto* call : annotations) {
        auto& h = p.handles[handles.at(call)];
        h.source = lookup(call, 1);
        if (!h.source)
            continue;
        auto& origin = p.handles[*h.source];
        require(origin.origin != Origin::annotation, "Repeated handle annotation");
        h.resource = origin.resource;
        h.index = origin.index;
        h.dynamic_index = origin.dynamic_index;
        h.array_offset = origin.array_offset;
        h.nonuniform = origin.nonuniform;
        check_annotation(p, h);
    }
    for (auto [call, spec] : samples) {
        auto code = constant(call->getArgOperand(0), 32);
        auto& s = p.samples.emplace_back(sites.at(call), code);
        s.node = value(call);
        auto& node = g.nodes[uint32_t(s.node)];
        node.kind = Kind::sample;
        node.index = uint32_t(p.samples.size() - 1);
        // Even an unknown signature denotes an occurrence. Keep its raw
        // arguments available, without assuming the binding positions.
        try {
            require(code == uint32_t(spec.code), "Sample opcode and callee disagree");
            auto suffix = call->getCalledFunction()->getName().drop_front(6).split('.').second;
            check_sample(*call, spec, suffix, p.model);
            s.texture = lookup(call, operand::kTextureSampleTexHandleOpIdx);
            s.sampler = lookup(call, operand::kTextureSampleSamplerHandleOpIdx);
            check_binding(p, s, false, *call, spec.comparison);
            check_binding(p, s, true, *call, spec.comparison);
        } catch (const std::runtime_error& e) {
            issue(node, e.what());
        }
    }
    for (auto* c : reads) {
        require(c->arg_size() >= 2, "Missing read handle");
        auto h = lookup(c, 1);
        try {
            read(*c, constant(c->getArgOperand(0), 32), h ? &p.handles[*h] : nullptr);
        } catch (const std::runtime_error& e) {
            auto id = value(c);
            issue(g.nodes[uint32_t(id)], e.what());
        }
    }
}

void Trace::call(CallBase& c, Node& n, Args& args) {
    auto* fn = c.getCalledFunction();
    bool dxil = fn && fn->getName().starts_with("dx.op.");
    if (dxil)
        n.dxil = constant(c.getArgOperand(0), 32);
    if (n.kind == Kind::handle) {
        auto& h = p.handles[n.index];
        unsigned i = h.origin == Origin::range_id  ? operand::kCreateHandleResIndexOpIdx
                     : h.origin == Origin::binding ? operand::kCreateHandleFromBindingResIndexOpIdx
                                                   : 1;
        if (h.origin != Origin::annotation && !h.index && !h.dynamic_index)
            issue(n, "Unresolved descriptor index");
        args.push_back(value(c.getArgOperand(i)));
        return;
    }
    for (unsigned i = dxil ? 1 : 0; i < c.arg_size(); ++i) {
        auto* arg = c.getArgOperand(i);
        if (llvm::isa<llvm::UndefValue>(arg) && !llvm::isa<llvm::PoisonValue>(arg) &&
            optional_slot(g, n, i, c.arg_size())) {
            auto ty = type(arg->getType());
            auto [it, fresh] = unused.try_emplace(ty);
            if (fresh)
                it->second = add({.kind = Kind::unused, .type = ty});
            args.push_back(it->second);
        } else
            args.push_back(value(arg));
    }
    if (n.kind == Kind::input)
        return;
    if (n.kind == Kind::sample || n.kind == Kind::read) {
        if (c.arg_size() > 1 && (llvm::isa<llvm::UndefValue>(c.getArgOperand(1)) ||
                                 (n.kind == Kind::sample && c.arg_size() > 2 &&
                                  llvm::isa<llvm::UndefValue>(c.getArgOperand(2)))))
            issue(n, "Undefined resource handle");
        return;
    }
    if (dxil && check_math(c, Op(n.dxil))) {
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
