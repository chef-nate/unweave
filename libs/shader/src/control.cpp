#include "trace.hpp"
#include <algorithm>
#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SCCIterator.h>
#include <llvm/Analysis/AssumptionCache.h>
#include <llvm/Analysis/CFG.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/PostDominators.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/IR/Constants.h>

namespace unweave::shader {
void Trace::control() {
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
    llvm::ReversePostOrderTraversal<llvm::Function*> rpo(&entry);
    for (auto it = llvm::scc_begin(&entry); !it.isAtEnd(); ++it) {
        if (!it.hasCycle())
            continue;
        for (auto* b : *it)
            g.blocks[block_ids.at(b)].cycle =
                loops.getLoopFor(b) ? Block::Cycle::natural : Block::Cycle::irreducible;
    }
    if (!loops.empty() && !llvm::containsIrreducibleCFG<llvm::BasicBlock*>(rpo, loops)) {
        llvm::TargetLibraryInfoImpl impl(entry.getParent()->getTargetTriple());
        llvm::TargetLibraryInfo tli(impl);
        llvm::AssumptionCache ac(entry);
        llvm::ScalarEvolution se(entry, tli, ac, dom, loops);
        // Preorder assigns the parent first. Retain the whole nest only
        // when every level has a unique back edge and a possible exit.
        for (auto* outer : loops) {
            auto nest = outer->getLoopsInPreorder();
            if (std::ranges::any_of(nest, [](auto* loop) {
                    return !loop->getLoopLatch() || loop->hasNoExitBlocks();
                }))
                continue;
            for (auto* loop : nest) {
                auto header = block_ids.at(loop->getHeader());
                auto index = uint32_t(g.loops.size());
                auto* exiting = loop->getExitingBlock();
                g.blocks[header].trip_count = se.getSmallConstantTripCount(loop);
                g.loops.push_back({header, block_ids.at(loop->getLoopLatch()),
                                   exiting ? block_ids.at(exiting) : UINT32_MAX,
                                   se.getSmallConstantMaxTripCount(loop), g.blocks[header].loop});
                for (auto* block : loop->blocks())
                    g.blocks[block_ids.at(block)].loop = index;
            }
        }
    }
    incoming.resize(blocks.size());
    std::vector<Args> controls(blocks.size());
    for (uint32_t i = 0; i < blocks.size(); ++i) {
        auto* term = blocks[i]->getTerminator();
        if (llvm::isa<llvm::ReturnInst>(term)) {
            g.blocks[i].returns = true;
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

    // Post-dominance assumes eventual exit. After a cycle, follow the
    // actual incoming edge alternatives so a use cannot bypass the exit test.
    std::vector<bool> depends_on_loop(blocks.size());
    for (auto* block : rpo) {
        auto i = block_ids.at(block);
        order.push_back(i);
        auto& b = g.blocks[i];
        Node reach{.kind = Kind::any, .type = boolean, .site = b.first};
        bool cyclic = b.cycle != Block::Cycle::none;
        if (cyclic) {
            // Each arrival takes exactly one incoming edge. On a back edge
            // the predecessor values belong to the preceding visit.
            reach.kind = Kind::visit;
            reach.index = i;
            if (b.loop == UINT32_MAX ||
                (!g.blocks[g.loops[b.loop].header].trip_count && !g.loops[b.loop].max_visits))
                reach.requirements.conditions |= Requirements::termination;
        }
        depends_on_loop[i] = cyclic || std::ranges::any_of(incoming[i], [&](auto e) {
                                 return depends_on_loop[g.edges[e].from];
                             });
        if (depends_on_loop[i]) {
            controls[i].clear();
            for (auto e : incoming[i])
                controls[i].push_back(g.edges[e].guard);
        }
        if (cyclic && b.loop == UINT32_MAX)
            issue(reach, b.cycle == Block::Cycle::natural ? "Loop iteration unresolved"
                                                          : "Irreducible control flow");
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
    if (std::ranges::contains(depends_on_loop, true)) {
        Args returned;
        for (auto i : exits)
            returned.push_back(g.blocks[i].guard);
        Node normal{.kind = Kind::any, .type = boolean};
        // A non-returning arm can be absent from every normal exit slice.
        if (std::ranges::any_of(g.blocks, [](auto& b) {
                return b.cycle != Block::Cycle::none && b.loop == UINT32_MAX;
            }))
            normal.requirements.conditions = Requirements::termination;
        if (returned.empty())
            issue(normal, "No normal loop exit");
        effects.push_back(add(normal, returned));
    }
}

// The same predecessor rule applies to output registers and private array
// elements. Allocate header phis before visiting their bodies, and fill all
// back edges from the predecessor's final state, never a partially updated one.
Trace::Args Trace::propagate(const Args& initial, llvm::function_ref<bool(uint32_t)> modified,
                             llvm::function_ref<void(uint32_t, Args&)> transfer,
                             bool merge_returns) {
    std::vector<Args> last(blocks.size());
    llvm::SmallVector<std::pair<uint32_t, Args>, 2> deferred;
    auto merge = [&](uint32_t block, Args& state, bool patch = false) {
        Args args;
        for (size_t j = 0; j < initial.size(); ++j) {
            args.clear();
            if (block == UINT32_MAX) {
                for (auto i : exits)
                    args.append({g.blocks[i].guard, last[i][j]});
            } else {
                for (auto e : incoming[block]) {
                    auto& edge = g.edges[e];
                    args.append({edge.guard, last[edge.from][j]});
                }
            }
            if (patch) {
                assign(state[j], g[state[j]], args);
                continue;
            }
            auto common = args[1];
            for (size_t i = 3; i < args.size(); i += 2)
                if (args[i] != common) {
                    common =
                        add({.kind = Kind::phi, .type = g[initial[j]].type, .block = block}, args);
                    break;
                }
            state.push_back(common);
        }
    };
    for (auto i : order) {
        auto& state = last[i];
        auto& block = g.blocks[i];
        bool header = block.loop != UINT32_MAX && g.loops[block.loop].header == i;
        if (header && incoming[i].size() == 2 && !modified(block.loop)) {
            for (auto e : incoming[i])
                if (auto from = g.edges[e].from; !g.in_loop(from, block.loop))
                    state = last[from];
        } else if (block.cycle != Block::Cycle::none && (block.loop == UINT32_MAX || header)) {
            for (auto id : initial)
                state.push_back(add({.kind = Kind::phi, .type = g[id].type, .block = i}));
            deferred.emplace_back(i, state);
        } else if (incoming[i].empty())
            state = initial;
        else if (incoming[i].size() == 1)
            state = last[g.edges[incoming[i][0]].from];
        else
            merge(i, state);
        transfer(i, state);
    }
    for (auto& [i, start] : deferred)
        merge(i, start, true);
    Args result;
    if (merge_returns)
        merge(UINT32_MAX, result);
    return result;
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
    g.returned = normal;
    // Keep physical write order within each destination. Most components
    // have one unconditional definition and need no CFG state propagation.
    llvm::DenseMap<std::pair<uint32_t, uint32_t>, llvm::SmallVector<const Write*, 1>> writes;
    for (auto& w : g.writes)
        writes[{w.element, w.column}].push_back(&w);
    struct State {
        NodeId value, written;
    };
    llvm::DenseMap<uint32_t, NodeId> unwritten;
    auto resolve = [&](Component component, uint32_t ty) -> State {
        auto& candidates = writes[{component.element, component.column}];
        llvm::SmallVector<const Write*, 2> matches;
        for (auto* w : candidates) {
            auto& row = g[w->row];
            if (row.kind != Kind::constant || row.bits == component.row)
                matches.push_back(w);
        }
        if (!p.geometry && !exits.empty() && matches.size() == 1 &&
            g[matches[0]->row].kind == Kind::constant && std::ranges::all_of(exits, [&](auto exit) {
                return dom.dominates(blocks[matches[0]->block], blocks[exit]);
            }))
            return {matches[0]->value, yes};
        auto [it, fresh] = unwritten.try_emplace(ty);
        if (fresh)
            it->second = add({.kind = Kind::unwritten, .type = ty});
        State initial{it->second, no};
        if (!p.geometry && (matches.empty() || exits.empty()))
            return initial;
        auto modified = [&](uint32_t loop) {
            return p.geometry ||
                   std::ranges::any_of(matches, [&](auto* w) { return g.in_loop(w->block, loop); });
        };
        auto transfer = [&](uint32_t i, Args& state) {
            auto write = matches.begin();
            auto apply = [&](Site until) {
                while (write != matches.end() && (*write)->site < until) {
                    const auto& w = **write++;
                    if (w.block != i)
                        continue;
                    if (g[w.row].kind == Kind::constant) {
                        state = {w.value, yes};
                    } else {
                        auto expected = value(
                            llvm::ConstantInt::get(llvm::Type::getInt32Ty(ctx), component.row));
                        auto match = add({.kind = Kind::equal,
                                          .requirements = {.conditions = Requirements::bounds},
                                          .type = boolean},
                                         {w.row, expected});
                        state[0] =
                            add({.kind = Kind::select, .type = ty}, {match, w.value, state[0]});
                        if (state[1] != yes)
                            state[1] = add({.kind = Kind::any, .type = boolean}, {match, state[1]});
                    }
                }
            };
            for (auto& event : g.streams) {
                auto n = g[event.node];
                if (n.block != i || n.kind != Kind::emit)
                    continue;
                apply(n.site);
                auto written =
                    add({.kind = Kind::all, .type = boolean}, {state[1], g.blocks[i].guard});
                event.components.push_back({component, state[0], written, written});
                state = {initial.value, initial.written};
            }
            apply(UINT32_MAX);
        };
        auto result = propagate({initial.value, initial.written}, modified, transfer, !p.geometry);
        if (p.geometry)
            return initial;
        return {result[0], result[1]};
    };
    auto trace = [&](Component component, uint32_t ty) {
        auto [raw, written] = resolve(component, ty);
        if (p.geometry)
            return;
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
        if (!g.output(c) && !std::ranges::any_of(g.streams, [&](auto& e) {
                return std::ranges::contains(e.components, c, &Output::component);
            }))
            throw SelectionError("No such output signature component");
}
} // namespace unweave::shader
