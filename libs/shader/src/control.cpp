#include "trace.hpp"
#include <algorithm>
#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SCCIterator.h>
#include <llvm/Analysis/AssumptionCache.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/PostDominators.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/IR/Constants.h>

namespace unweave::shader {
namespace {
// Only accept a canonical counter with a positive, representable exit limit.
// Keep the original SSA recurrence, including the order of floating-point ops.
unsigned fixed_visits(llvm::Loop& loop, llvm::ScalarEvolution& se) {
    auto* header = loop.getHeader();
    auto* branch = llvm::dyn_cast<llvm::CondBrInst>(header->getTerminator());
    if (!branch || !header->hasNPredecessors(2))
        return 0;
    auto* induction = loop.getCanonicalInductionVariable();
    auto* cmp = llvm::dyn_cast<llvm::ICmpInst>(branch->getCondition());
    auto exit_test =
        branch->getSuccessor(0) == header ? llvm::ICmpInst::ICMP_NE : llvm::ICmpInst::ICMP_EQ;
    if (!induction || !cmp || cmp->getPredicate() != exit_test ||
        cmp->getOperand(0) != induction->getIncomingValueForBlock(header))
        return 0;
    auto* limit = llvm::dyn_cast<llvm::ConstantInt>(cmp->getOperand(1));
    if (!limit || !limit->getValue().isStrictlyPositive())
        return 0;
    for (auto& inst : *header) {
        if (auto* call = llvm::dyn_cast<llvm::CallBase>(&inst)) {
            auto* fn = call->getCalledFunction();
            if (!fn || !fn->getName().starts_with("dx.op.") || call->getType()->isVoidTy() ||
                !call->onlyReadsMemory())
                return 0;
        } else if (inst.mayReadOrWriteMemory() || llvm::isa<llvm::AllocaInst>(inst))
            return 0;
    }
    return se.getSmallConstantTripCount(&loop);
}
} // namespace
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
    llvm::SmallVector<llvm::Loop*, 2> candidates;
    for (auto it = llvm::scc_begin(&entry); !it.isAtEnd(); ++it) {
        if (!it.hasCycle())
            continue;
        if (it->size() == 1)
            if (auto* loop = loops.getLoopFor(it->front()))
                candidates.push_back(loop);
        for (auto* b : *it)
            g.blocks[block_ids.at(b)].cycle =
                loops.getLoopFor(b) ? Block::Cycle::natural : Block::Cycle::irreducible;
    }
    if (!candidates.empty()) {
        llvm::TargetLibraryInfoImpl impl(entry.getParent()->getTargetTriple());
        llvm::TargetLibraryInfo tli(impl);
        llvm::AssumptionCache ac(entry);
        llvm::ScalarEvolution se(entry, tli, ac, dom, loops);
        for (auto* loop : candidates)
            g.blocks[block_ids.at(loop->getHeader())].trip_count = fixed_visits(*loop, se);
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

    // Post-dominance assumes eventual exit. After a cycle, follow the
    // actual incoming edge alternatives so a use cannot bypass the exit test.
    std::vector<bool> depends_on_loop(blocks.size());
    for (auto* block : llvm::ReversePostOrderTraversal<llvm::Function*>(&entry)) {
        auto i = block_ids.at(block);
        order.push_back(i);
        auto& b = g.blocks[i];
        Node reach{.kind = Kind::any, .type = boolean, .site = b.first};
        bool unresolved = b.cycle != Block::Cycle::none && !b.trip_count;
        depends_on_loop[i] = unresolved || std::ranges::any_of(incoming[i], [&](auto e) {
                                 return depends_on_loop[g.edges[e].from];
                             });
        if (depends_on_loop[i]) {
            controls[i].clear();
            for (auto e : incoming[i])
                controls[i].push_back(g.edges[e].guard);
        }
        if (unresolved)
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
    if (!exits.empty() && std::ranges::contains(depends_on_loop, true)) {
        Args returned;
        for (auto i : exits)
            returned.push_back(g.blocks[i].guard);
        effects.push_back(add({.kind = Kind::any, .type = boolean}, returned));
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
    // Keep physical write order within each destination. Most components
    // have one unconditional definition and need no CFG state propagation.
    llvm::DenseMap<std::pair<uint32_t, uint32_t>, llvm::SmallVector<const Write*, 1>> writes;
    for (auto& w : g.writes)
        writes[{w.element, w.column}].push_back(&w);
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
    std::vector<State> last;
    auto resolve = [&](Component component, uint32_t ty) -> State {
        auto& candidates = writes[{component.element, component.column}];
        llvm::SmallVector<const Write*, 2> matches;
        for (auto* w : candidates) {
            auto& row = g[w->row];
            if (row.kind != Kind::constant || row.bits == component.row)
                matches.push_back(w);
        }
        if (!exits.empty() && matches.size() == 1 && matches[0]->guard == yes &&
            g[matches[0]->row].kind == Kind::constant)
            return {matches[0]->value, yes};
        auto [it, fresh] = unwritten.try_emplace(ty);
        if (fresh)
            it->second = add({.kind = Kind::unwritten, .type = ty});
        State initial{it->second, no};
        if (matches.empty() || exits.empty())
            return initial;
        last.resize(blocks.size());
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
            if (g.blocks[i].trip_count) {
                // Proven bodies cannot write outputs. Forward the incoming
                // definitions without synthesising a cyclic output phi.
                for (auto index : incoming[i])
                    if (auto from = g.edges[index].from; from != i)
                        state = last[from];
            } else if (g.blocks[i].cycle != Block::Cycle::none) {
                state = {add({.kind = Kind::phi, .type = ty}),
                         add({.kind = Kind::phi, .type = boolean})};
                deferred.push_back({i, state});
            } else if (!incoming[i].empty()) {
                Args values, coverage;
                alternatives(i, values, coverage);
                state = {merge(ty, values), merge(boolean, coverage)};
            }
            for (auto* write : matches) {
                const auto& w = *write;
                if (w.block != i)
                    continue;
                if (g[w.row].kind == Kind::constant) {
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
        return {merge(ty, values), merge(boolean, coverage)};
    };
    auto trace = [&](Component component, uint32_t ty) {
        auto [raw, written] = resolve(component, ty);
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
