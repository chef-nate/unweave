#include <algorithm>
#include <unweave/computation.hpp>

namespace unweave::shader {
std::span<const NodeId> Graph::operands(NodeId id) const {
    auto& n = (*this)[id];
    return std::span(children).subspan(n.first, n.count);
}

const Output* Graph::output(Component c) const {
    auto it = std::ranges::find(outputs, c, &Output::component);
    return it == outputs.end() ? nullptr : &*it;
}

bool Graph::in_loop(uint32_t block, uint32_t loop) const {
    for (auto i = blocks.at(block).loop; i != UINT32_MAX; i = loops.at(i).parent)
        if (i == loop)
            return true;
    return false;
}

std::vector<Event> Graph::events() const {
    std::vector<Event> result;
    using Type = Event::Type;
    for (uint32_t i = 0; i < nodes.size(); ++i) {
        auto& n = nodes[i];
        Type type;
        switch (n.kind) {
        case Kind::sample:
            type = Type::sample;
            break;
        case Kind::read:
            type = Type::read;
            break;
        case Kind::store:
            type = Type::store;
            break;
        case Kind::lookup:
            type = Type::lookup;
            break;
        case Kind::definition:
            type = Type::definition;
            break;
        case Kind::occurred:
            type = Type::discard;
            break;
        case Kind::unknown_effect:
            type = Type::unknown;
            break;
        default:
            continue;
        }
        result.push_back({n.site, n.block, type, type == Type::discard ? n.index : i});
    }
    for (uint32_t i = 0; i < writes.size(); ++i)
        result.push_back({writes[i].site, writes[i].block, Type::write, i});
    std::ranges::sort(result, {}, &Event::site);
    return result;
}

static Slice dependencies(const Graph& g, std::span<const NodeId> roots, bool execution) {
    Slice result;
    std::vector<bool> seen(g.nodes.size());
    auto add = [&](NodeId id) {
        if (!seen.at(uint32_t(id))) {
            seen[uint32_t(id)] = true;
            result.nodes.push_back(id);
        }
    };
    for (auto root : roots)
        add(root);
    for (size_t i = 0; i < result.nodes.size(); ++i) {
        auto id = result.nodes[i];
        auto& node = g[id];
        result.requirements.inputs |= node.requirements.inputs;
        result.requirements.conditions |= node.requirements.conditions;
        if (node.issue != UINT32_MAX)
            result.issues.push_back(node.issue);
        for (auto child : g.operands(id))
            add(child);
        if (execution && node.block != UINT32_MAX && node.kind != Kind::edge)
            add(g.guard(id));
    }
    return result;
}

Slice Graph::slice(NodeId root, bool execution) const {
    return dependencies(*this, {&root, 1}, execution);
}
Slice Graph::slice(const Output& o) const {
    NodeId roots[] = {o.value, o.written, o.visible};
    return dependencies(*this, roots, true);
}

std::vector<std::vector<Use>> Graph::uses() const {
    std::vector<std::vector<Use>> result(nodes.size());
    for (uint32_t i = 0; i < nodes.size(); ++i) {
        uint32_t position = 0;
        for (auto child : operands(NodeId(i)))
            result[uint32_t(child)].push_back({NodeId(i), position++});
    }
    return result;
}

std::optional<uint64_t> Read::byte_offset(const Graph& graph, uint32_t lane) const {
    if (!width || lane >= 32 || !(mask & (1u << lane)) || !stride ||
        graph[index].kind != Kind::constant)
        return {};
    uint64_t start = graph[index].bits * stride;
    if (offset != NodeId::none) {
        if (graph[offset].kind != Kind::constant)
            return {};
        start += graph[offset].bits;
    }
    return start + uint64_t(lane) * lane_stride;
}
} // namespace unweave::shader
