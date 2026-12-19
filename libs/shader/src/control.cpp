#include "trace.hpp"
#include <algorithm>
#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SCCIterator.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/PostDominators.h>
#include <llvm/IR/Constants.h>

namespace unweave::shader {
void Trace::control() {
    llvm::DominatorTree dom(entry);
    llvm::PostDominatorTree post(entry);
    llvm::LoopInfo loops(dom);
    Site site = 0;
    for (auto& block : entry) {
        if (dom.isReachableFromEntry(&block)) {
            block_ids[&block] = uint32_t(blocks.size());
            blocks.push_back(&block);
            g.blocks.push_back({site, yes});
        }
        for (auto& inst : block)
            sites[&inst] = site++;
    }
    for (auto it = llvm::scc_begin(&entry); !it.isAtEnd(); ++it) {
        if (!it.hasCycle())
            continue;
        for (auto* b : *it)
            g.blocks[block_ids.at(b)].cycle =
                loops.getLoopFor(b) ? Block::Cycle::natural : Block::Cycle::irreducible;
    }
    incoming.resize(blocks.size());
    std::vector<Args> controls(blocks.size());
    for (uint32_t i = 0; i < blocks.size(); ++i) {
        auto* term = blocks[i]->getTerminator();
        if (llvm::isa<llvm::ReturnInst>(term)) {
            exits.push_back(i);
            continue;
        }
        auto* branch = llvm::dyn_cast<llvm::CondBrInst>(term);
        auto* sw = llvm::dyn_cast<llvm::SwitchInst>(term);
        if (!branch && !sw && !llvm::isa<llvm::UncondBrInst>(term)) {
            Node unknown{
                .kind = Kind::unsupported, .type = boolean, .site = sites.at(term), .block = i};
            issue(unknown, "Unsupported termination or control flow");
            effects.push_back(add(unknown));
        }
        for (unsigned s = 0; s < term->getNumSuccessors(); ++s) {
            auto* dest = term->getSuccessor(s);
            auto to = block_ids.at(dest);
            auto index = uint32_t(g.edges.size());
            Node edge{.kind = Kind::edge,
                      .type = boolean,
                      .site = sites.at(term),
                      .block = i,
                      .index = index};
            auto test = Edge::Test::jump;
            if (branch)
                test = s ? Edge::Test::when_false : Edge::Test::when_true;
            if (sw)
                test = s ? Edge::Test::case_value : Edge::Test::otherwise;
            auto id = add(edge);
            incoming[to].push_back(index);
            g.edges.push_back({i, to, s, test, id});
            // Edge control dependence stops at the source's immediate postdominator.
            if (post.dominates(dest, blocks[i]))
                continue;
            auto* stop = post.getNode(blocks[i])->getIDom();
            for (auto* n = post.getNode(dest); n && n != stop; n = n->getIDom())
                if (auto* b = n->getBlock())
                    controls[block_ids.at(b)].push_back(id);
        }
    }

    for (uint32_t i = 0; i < blocks.size(); ++i) {
        auto& b = g.blocks[i];
        Node reach{.kind = Kind::any, .type = boolean, .site = b.first};
        if (b.cycle != Block::Cycle::none) {
            // A cyclic reachability equation describes alternatives across
            // iterations. Do not assert that a loop terminates or executes once.
            controls[i].clear();
            for (auto e : incoming[i])
                controls[i].push_back(g.edges[e].guard);
            issue(reach, b.cycle == Block::Cycle::natural ? "Loop iteration unresolved"
                                                          : "Irreducible control flow");
        }
        if (!controls[i].empty())
            b.guard = add(reach, controls[i]);
    }
    for (auto& e : g.edges) {
        Args args{g.blocks[e.from].guard};
        auto* term = blocks[e.from]->getTerminator();
        if (auto* br = llvm::dyn_cast<llvm::CondBrInst>(term))
            args.push_back(value(br->getCondition()));
        if (auto* sw = llvm::dyn_cast<llvm::SwitchInst>(term)) {
            args.push_back(value(sw->getCondition()));
            if (e.test == Edge::Test::otherwise)
                for (auto c : sw->cases())
                    args.push_back(value(c.getCaseValue()));
            else {
                auto position = e.successor;
                args.push_back(value((sw->case_begin() + (position - 1))->getCaseValue()));
            }
        }
        assign(e.guard, g[e.guard], args);
    }
    for (auto& b : g.blocks)
        if (b.cycle != Block::Cycle::none) {
            Node termination{.kind = Kind::unsupported, .type = boolean, .site = b.first};
            issue(termination, "Normal exit depends on unresolved loop termination");
            Args guards;
            for (auto& edge : g.edges)
                if (g.blocks[edge.from].cycle != Block::Cycle::none)
                    guards.push_back(edge.guard);
            effects.push_back(add(termination, guards));
            break;
        }
}

void Trace::outputs() {
    auto& ctx = entry.getContext();
    for (auto& d : g.discards)
        kills.push_back(d.effective);
    g.discarded = kills.empty() ? no : add({.kind = Kind::any, .type = boolean}, kills);
    NodeId survives =
        kills.empty() ? yes : add({.kind = Kind::negate, .type = boolean}, {g.discarded});
    NodeId normal = effects.empty() ? yes : add({.kind = Kind::all, .type = boolean}, effects);
    if (exits.empty() && effects.empty())
        normal = no;
    std::vector<uint32_t> order;
    for (auto* b : llvm::ReversePostOrderTraversal<llvm::Function*>(&entry))
        order.push_back(block_ids.at(b));

    struct State {
        NodeId value, written;
    };
    auto merge = [&](uint32_t ty, const Args& args) {
        auto common = args[1];
        for (size_t i = 3; i < args.size(); i += 2)
            if (args[i] != common)
                return add({.kind = Kind::phi, .type = ty}, args);
        return common;
    };
    llvm::DenseMap<uint32_t, NodeId> unwritten;
    auto trace = [&](Component component, uint32_t ty) {
        auto [it, fresh] = unwritten.try_emplace(ty);
        if (fresh)
            it->second = add({.kind = Kind::unwritten, .type = ty});
        State initial{it->second, no};
        std::vector<State> last(blocks.size());
        struct Deferred {
            uint32_t block;
            State start;
        };
        std::vector<Deferred> deferred;
        auto alternatives = [&](uint32_t block, Args& values, Args& coverage) {
            for (auto index : incoming[block]) {
                auto& e = g.edges[index];
                values.append({e.guard, last[e.from].value});
                coverage.append({e.guard, last[e.from].written});
            }
        };
        for (auto i : order) {
            auto state = initial;
            if (g.blocks[i].cycle != Block::Cycle::none) {
                state = {add({.kind = Kind::phi, .type = ty}),
                         add({.kind = Kind::phi, .type = boolean})};
                deferred.push_back({i, state});
            } else if (!incoming[i].empty()) {
                Args values, coverage;
                alternatives(i, values, coverage);
                state = {merge(ty, values), merge(boolean, coverage)};
            }
            for (auto& w : g.writes) {
                if (w.block != i || w.element != component.element || w.column != component.column)
                    continue;
                auto row = g[w.row];
                if (row.kind == Kind::constant) {
                    if (row.bits == component.row)
                        state = {w.value, yes};
                } else {
                    auto expected =
                        value(llvm::ConstantInt::get(llvm::Type::getInt32Ty(ctx), component.row));
                    auto match = add({.kind = Kind::equal, .type = boolean}, {w.row, expected});
                    state.value =
                        add({.kind = Kind::select, .type = ty}, {match, w.value, state.value});
                    if (state.written != yes)
                        state.written =
                            add({.kind = Kind::any, .type = boolean}, {match, state.written});
                }
            }
            last[i] = state;
        }
        for (auto [i, start] : deferred) {
            Args values, coverage;
            alternatives(i, values, coverage);
            assign(start.value, g[start.value], values);
            assign(start.written, g[start.written], coverage);
        }
        Args values, coverage;
        for (auto i : exits) {
            values.append({g.blocks[i].guard, last[i].value});
            coverage.append({g.blocks[i].guard, last[i].written});
        }
        auto raw = exits.empty() ? initial.value : merge(ty, values);
        auto written = exits.empty() ? no : merge(boolean, coverage);
        if (normal != yes)
            written = add({.kind = Kind::all, .type = boolean}, {written, normal});
        auto visible = survives == yes
                           ? written
                           : add({.kind = Kind::all, .type = boolean}, {written, survives});
        g.outputs.push_back({component, raw, written, visible});
    };
    for (auto& e : p.outputs) {
        auto ty = type(signature_type(e));
        for (uint32_t row = 0; row < e.rows; ++row)
            for (uint32_t col = 0; col < e.columns; ++col) {
                Component component{e.id, row, col};
                if (selected.empty() || std::ranges::contains(selected, component))
                    trace(component, ty);
            }
    }
    for (auto c : selected)
        if (!g.output(c))
            throw SelectionError("No such output signature component");
}
} // namespace unweave::shader
