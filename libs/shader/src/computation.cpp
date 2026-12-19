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

Slice Graph::slice(NodeId root, bool execution) const {
    Slice result;
    std::vector<bool> seen(nodes.size());
    auto add = [&](NodeId id) {
        if (!seen.at(uint32_t(id))) {
            seen[uint32_t(id)] = true;
            result.nodes.push_back(id);
        }
    };
    add(root);
    for (size_t i = 0; i < result.nodes.size(); ++i) {
        auto id = result.nodes[i];
        auto& node = (*this)[id];
        if (node.issue != UINT32_MAX)
            result.issues.push_back(node.issue);
        for (auto child : operands(id))
            add(child);
        if (execution && node.block != UINT32_MAX && node.kind != Kind::edge)
            add(blocks[node.block].guard);
    }
    return result;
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
