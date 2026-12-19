#include "DxilConstants.h"
#include "decode.hpp"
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
using Kind = dx::ResourceKind;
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
    require(a.kind && a.kind < uint32_t(Kind::NumEntries), "Unknown annotation kind");
    auto kind = Kind(a.kind);
    if (dx::IsTyped(kind)) {
        a.component = data & 255;
        a.components = (data >> 8) & 255;
        a.samples = (data >> 16) & 255;
    } else if (kind == Kind::CBuffer)
        a.bytes = data;
    else if (kind == Kind::StructuredBuffer)
        a.stride = data;
    else if (kind == Kind::FeedbackTexture2D || kind == Kind::FeedbackTexture2DArray)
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

using Sites = llvm::DenseMap<Value*, Site>;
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
    else
        p.issues.push_back({site, "Unresolved descriptor index"});
    return h;
}

void check_annotation(const Program& p, const Handle& h) {
    const auto& a = *h.properties;
    if (!h.resource) {
        if (h.source) {
            auto origin = p.handles[*h.source].origin;
            require((origin == Origin::sampler_heap) == (a.kind == uint32_t(Kind::Sampler)),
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
            require(h.properties->kind == uint32_t(Kind::Sampler) &&
                        h.properties->comparison_or_counter == comparison,
                    "Invalid sampler annotation");
        return;
    }
    if (!r && !h.properties)
        return;
    Kind kind = Kind(r ? r->binding.kind : h.properties->kind);
    require(dx::IsAnyTexture(kind) && kind != Kind::Texture2DMS && kind != Kind::Texture2DMSArray &&
                !(kind == Kind::Texture3D && comparison),
            "Invalid sampled texture kind");
    unsigned coords = kind == Kind::Texture1D || kind == Kind::Texture1DArray   ? 1
                      : kind == Kind::Texture2D || kind == Kind::Texture2DArray ? 2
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
} // namespace

void operations(llvm::Function& entry, Program& p) {
    Sites sites;
    for (auto& inst : llvm::instructions(entry))
        sites[&inst] = Site(sites.size());

    llvm::DenseMap<Value*, size_t> handles;
    llvm::SmallVector<CallBase*> annotations;
    struct PendingSample {
        CallBase* call;
        const SampleOp& op;
    };
    llvm::SmallVector<PendingSample> samples;
    for (auto& inst : llvm::instructions(entry)) {
        auto site = sites.at(&inst);
        precision(inst, site, p);
        auto* call = llvm::dyn_cast<CallBase>(&inst);
        if (!call)
            continue;
        auto* fn = call->getCalledFunction();
        if (!fn || !fn->getName().starts_with("dx.op."))
            continue;
        require(fn->isDeclaration() && !fn->isVarArg() && !call->arg_empty(),
                "Invalid DXIL operation");
        auto op = Op(constant(call->getArgOperand(operand::kOpcodeIdx), 32));
        auto [name, suffix] = fn->getName().drop_front(6).split('.');
        for (auto& spec : sample_ops) {
            if (op != spec.code && name != spec.name)
                continue;
            require(op == spec.code && name == spec.name, "Sample opcode and callee disagree");
            check_sample(*call, spec, suffix, p.model);
            samples.push_back({call, spec});
            break;
        }
        auto matches = [&](Op expected, llvm::StringRef callee) {
            if (op != expected && name != callee)
                return false;
            require(op == expected && name == callee && suffix.empty() &&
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
        } else
            continue;
        handles[call] = p.handles.size() - 1;
    }
    // A dominating definition may occur later in physical block order.
    auto lookup = [&](CallBase* call, unsigned operand) -> std::optional<size_t> {
        auto it = handles.find(call->getArgOperand(operand));
        if (it != handles.end())
            return it->second;
        p.issues.push_back({sites.at(call), "Indirect handle requires propagation"});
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
        auto& s = p.samples.emplace_back(sites.at(call), uint32_t(spec.code),
                                         lookup(call, operand::kTextureSampleTexHandleOpIdx),
                                         lookup(call, operand::kTextureSampleSamplerHandleOpIdx));
        check_binding(p, s, false, *call, spec.comparison);
        check_binding(p, s, true, *call, spec.comparison);
    }
}
} // namespace unweave::shader
