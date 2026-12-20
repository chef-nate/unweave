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
        case Kind::wave:
            type = Type::wave;
            break;
        case Kind::barrier:
            type = Type::barrier;
            break;
        case Kind::atomic:
            type = Type::atomic;
            break;
        case Kind::shared_load:
            type = Type::shared_load;
            break;
        case Kind::shared_store:
            type = Type::shared_store;
            break;
        case Kind::shared_atomic:
            type = Type::shared_atomic;
            break;
        case Kind::emit:
            type = Type::emit;
            break;
        case Kind::cut:
            type = Type::cut;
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

static void dependencies_of(const Graph& g, NodeId id, bool execution, auto add) {
    for (auto child : g.operands(id))
        add(child);
    // Edge operands already include their source guard.
    if (execution && g[id].block != UINT32_MAX && g[id].kind != Kind::edge)
        add(g.guard(id));
}

static void include(Requirements& a, Requirements b) {
    a.inputs |= b.inputs;
    a.conditions |= b.conditions;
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
        include(result.requirements, node.requirements);
        if (node.issue != UINT32_MAX)
            result.issues.push_back(node.issue);
        dependencies_of(g, id, execution, add);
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

std::vector<Requirements> Graph::output_requirements() const {
    // Fold shared acyclic expressions once. On a back edge, use the normal
    // visited-set traversal rather than caching incomplete recurrence state.
    struct Summary {
        Requirements req;
        enum : uint8_t { unseen, active, ready } state{};
    };
    bool cyclic = !loops.empty();
    std::vector<Summary> memo(cyclic ? 0 : nodes.size());
    std::vector<NodeId> stack;
    std::vector<Requirements> result;
    result.reserve(outputs.size());
    for (auto& o : outputs) {
        if (!cyclic) {
            stack.assign({o.value, o.written, o.visible});
            while (!stack.empty() && !cyclic) {
                auto id = stack.back();
                auto& current = memo.at(uint32_t(id));
                if (current.state == Summary::unseen) {
                    current.state = Summary::active;
                    dependencies_of(*this, id, true, [&](NodeId child) {
                        auto state = memo.at(uint32_t(child)).state;
                        if (state == Summary::unseen)
                            stack.push_back(child);
                        else if (state == Summary::active)
                            cyclic = true;
                    });
                    continue;
                }
                stack.pop_back();
                if (current.state == Summary::active) {
                    current.req = (*this)[id].requirements;
                    dependencies_of(*this, id, true, [&](NodeId child) {
                        include(current.req, memo[uint32_t(child)].req);
                    });
                    current.state = Summary::ready;
                }
            }
        }
        if (cyclic)
            result.push_back(slice(o).requirements);
        else {
            auto& req = result.emplace_back();
            for (auto id : {o.value, o.written, o.visible})
                include(req, memo[uint32_t(id)].req);
        }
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

std::optional<uint64_t> Access::byte_offset(const Graph& graph, uint32_t lane) const {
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
