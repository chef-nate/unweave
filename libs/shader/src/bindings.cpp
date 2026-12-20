#include "DxilConstants.h"
#include "trace.hpp"
#include <llvm/ADT/DenseSet.h>

namespace unweave::shader {
namespace {
namespace dx = hlsl::DXIL;
using ResourceKind = dx::ResourceKind;
using Op = dx::OpCode;
using Origin = Handle::Origin;
using Address = Read::Address;

// Follow only handle alternatives. The graph retains each path and guard.
void alternatives(const Program& p, NodeId root, auto visit) {
    const auto& g = p.graph;
    if (g[root].kind == Kind::handle) {
        visit(p.handles[g[root].index]);
        return;
    }
    llvm::SmallDenseSet<uint32_t, 8> seen;
    llvm::SmallVector<NodeId, 8> pending{root};
    bool found = false;
    while (!pending.empty()) {
        auto id = pending.pop_back_val();
        if (!seen.insert(uint32_t(id)).second)
            continue;
        const auto& n = g[id];
        if (n.kind == Kind::handle) {
            visit(p.handles[n.index]);
            found = true;
            continue;
        }
        require(n.kind == Kind::select || n.kind == Kind::phi, "Unknown resource handle origin");
        auto args = g.operands(id);
        for (size_t i = 1; i < args.size(); i += n.kind == Kind::phi ? 2 : 1)
            pending.push_back(args[i]);
    }
    require(found, "No reaching resource handle");
}

void check_annotation(const Program& p, const Handle& h, const Properties& a) {
    require(h.origin != Origin::annotation, "Repeated handle annotation");
    if (!h.resource) {
        require((h.origin == Origin::sampler_heap) == (a.kind == uint32_t(ResourceKind::Sampler)),
                "Annotation disagrees with descriptor heap");
        return;
    }
    auto& r = p.resources[*h.resource];
    require(r.binding.kind == a.kind && (r.binding.category == ResourceClass::uav) == a.uav &&
                (!a.stride || !r.stride || a.stride == r.stride) &&
                (!a.bytes || !r.bytes || a.bytes == r.bytes) &&
                (!a.component || !r.component || a.component == r.component),
            "Handle annotation disagrees with declaration");
}

void check_binding(const Program& p, const Handle& h, const Sample& sample, bool sampler) {
    bool comparison = sample.comparison;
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
    require(r || (h.properties && !h.properties->uav), "Expected sampled texture handle");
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
    auto args = p.graph.operands(sample.node);
    // Graph operands omit the opcode.
    constexpr auto coord = dx::OperandIndex::kTextureSampleCoord0OpIdx - 1;
    constexpr auto offset = dx::OperandIndex::kTextureSampleOffset0OpIdx - 1;
    auto missing = [&](unsigned i) { return p.graph[args[i]].kind == Kind::unused; };
    for (unsigned i = 0; i < 4; ++i)
        require(missing(coord + i) == (i >= coords),
                "Sample coordinates disagree with texture dimension");
    bool has_offsets = !missing(offset);
    bool gather = sample.opcode == uint32_t(dx::OpCode::TextureGather);
    if (gather) {
        const auto& channel = p.graph[args[dx::OperandIndex::kTextureGatherChannelOpIdx - 1]];
        require((offsets == 2 || !offsets) && channel.kind == Kind::constant && channel.bits < 4,
                "Invalid gather channel or dimension");
    }
    for (unsigned i = 0; i < (gather ? 2 : 3); ++i) {
        require(missing(offset + i) == (!has_offsets || i >= offsets),
                "Sample offsets disagree with texture dimension");
        if (!gather && has_offsets && i < offsets && p.model.minor < 7) {
            const auto& n = p.graph[args[offset + i]];
            require(n.kind == Kind::constant && int32_t(n.bits) >= -8 && int32_t(n.bits) <= 7,
                    "Sample offset out of range");
        }
    }
}

// Keep a known address even when UAV memory effects remain unresolved.
bool resolve_address(const Program& p, Access& r) {
    const auto& g = p.graph;
    auto args = g.operands(r.node);
    auto op = Op(g[r.node].dxil);
    bool uav = false;
    bool atomic = g[r.node].kind == Kind::atomic;
    bool store = g[r.node].kind == Kind::store || atomic;
    unsigned coord = op == Op::AtomicBinOp ? dx::OperandIndex::kAtomicBinOpCoord0OpIdx - 1 : 1;
    if (store)
        r.index = args[coord];
    auto missing = [&](unsigned i) { return g[args[i]].kind == Kind::unused; };
    alternatives(p, args[0], [&](const Handle& h) {
        require(g[h.node].issue == UINT32_MAX, "Invalid read handle");
        auto* resource = h.resource ? &p.resources[*h.resource] : nullptr;
        auto* props = h.properties ? &*h.properties : nullptr;
        auto kind = ResourceKind(resource ? resource->binding.kind : props ? props->kind : 0);
        bool writable =
            (resource && resource->binding.category == ResourceClass::uav) || (props && props->uav);
        require(!store || writable, "Expected UAV destination");
        uav |= writable;
        if (store && dx::IsTyped(kind)) {
            auto component = props ? props->component : resource->component;
            auto& t =
                g.types[atomic ? g[r.node].type : g[args[op == Op::TextureStore ? 4 : 3]].type];
            bool integer = component == uint32_t(dx::ComponentType::I32) ||
                           component == uint32_t(dx::ComponentType::U32);
            require(component && (t.scalar == ValueType::Scalar::integer) == integer,
                    "Store type disagrees with view");
        }
        Address mode;
        uint32_t stride = 0;
        if (op == Op::CBufferLoadLegacy || op == Op::CBufferLoad) {
            require(kind == ResourceKind::CBuffer, "Expected cbuffer handle");
            mode = op == Op::CBufferLoadLegacy ? Address::legacy_row : Address::linear_bytes;
            stride = mode == Address::legacy_row ? 16 : 1;
        } else if (op == Op::TextureLoad || op == Op::TextureStore ||
                   (atomic && dx::IsAnyTexture(kind))) {
            require(dx::IsAnyTexture(kind), "Expected texture handle");
            if (store) {
                bool two = kind == ResourceKind::Texture2D;
                require((two || kind == ResourceKind::Texture2DArray ||
                         kind == ResourceKind::Texture3D) &&
                            missing(coord + 2) == two && g[args[coord]].kind != Kind::undefined &&
                            !missing(coord + 1) && g[args[coord + 1]].kind != Kind::undefined,
                        "Texture coordinates disagree with view");
            }
            mode = Address::texel;
        } else if (kind == ResourceKind::TypedBuffer &&
                   (atomic || op == Op::BufferLoad || op == Op::BufferStore))
            mode = Address::typed_element;
        else if (kind == ResourceKind::RawBuffer) {
            mode = Address::raw_bytes;
            stride = 1;
        } else {
            require(kind == ResourceKind::StructuredBuffer, "Unknown buffer addressing");
            mode = Address::structured;
            stride = props ? props->stride.value_or(0) : resource->stride.value_or(0);
            require(stride && !missing(coord + 1), "Missing structure stride or offset");
            r.offset = args[coord + 1];
        }
        require(r.address == Address::unresolved || (r.address == mode && r.stride == stride),
                "Conflicting buffer addressing across handle alternatives");
        r.address = mode;
        r.stride = stride;
    });
    return uav;
}
} // namespace

void Trace::bindings() {
    auto direct = [&](NodeId id) -> std::optional<size_t> {
        if (g[id].kind == Kind::handle)
            return g[id].index;
        return {};
    };
    for (auto& h : p.handles) {
        if (h.origin != Origin::annotation)
            continue;
        try {
            auto source = g.operands(h.node).front();
            h.source = direct(source);
            alternatives(p, source,
                         [&](const Handle& origin) { check_annotation(p, origin, *h.properties); });
            if (h.source) {
                auto& origin = p.handles[*h.source];
                h.resource = origin.resource;
                h.index = origin.index;
                h.dynamic_index = origin.dynamic_index;
                h.array_offset = origin.array_offset;
                h.nonuniform = origin.nonuniform;
            }
        } catch (const std::runtime_error& e) {
            issue(g.nodes[uint32_t(h.node)], e.what());
        }
    }
    for (auto id : positions) {
        try {
            alternatives(p, g.operands(id)[0], [&](const Handle& h) {
                auto* r = h.resource ? &p.resources[*h.resource] : nullptr;
                require(r || h.properties, "Missing texture view");
                auto kind = ResourceKind(r ? r->binding.kind : h.properties->kind);
                require((r ? r->binding.category == ResourceClass::srv : !h.properties->uav) &&
                            (kind == ResourceKind::Texture2DMS ||
                             kind == ResourceKind::Texture2DMSArray),
                        "Expected multisampled texture SRV");
            });
        } catch (const std::runtime_error& e) {
            issue(g.nodes[uint32_t(id)], e.what());
        }
    }
    for (auto& sample : p.samples) {
        auto& node = g.nodes[uint32_t(sample.node)];
        if (node.issue != UINT32_MAX)
            continue;
        auto args = g.operands(sample.node);
        sample.texture = direct(args[0]);
        sample.sampler = direct(args[1]);
        try {
            alternatives(p, args[0], [&](const Handle& h) { check_binding(p, h, sample, false); });
            alternatives(p, args[1], [&](const Handle& h) { check_binding(p, h, sample, true); });
        } catch (const std::runtime_error& e) {
            issue(node, e.what());
        }
    }
    auto resolve = [&](Access& r) {
        try {
            if (resolve_address(p, r) && g[r.node].kind == Kind::read) {
                auto n = g[r.node];
                auto operands = g.operands(r.node);
                Args args(operands.begin(), operands.end());
                args.push_back(writers());
                issue(n, "Unresolved UAV memory effects", true);
                assign(r.node, n, args);
            }
        } catch (const std::runtime_error& e) {
            r.address = Address::unresolved;
            r.offset = NodeId::none;
            r.stride = 0;
            issue(g.nodes[uint32_t(r.node)], e.what());
        }
    };
    for (auto& r : g.reads)
        resolve(r);
    for (auto& r : g.stores)
        resolve(r);
}
} // namespace unweave::shader
