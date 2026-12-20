#include "shader_fixture.hpp"
#include <algorithm>
#include <bit>
#include <unweave/shader.hpp>

using namespace fixture;
using namespace unweave::shader;
namespace {
Bytes shader(std::string body, std::string resources = {}) {
    std::string source = resources + R"(
declare float @dx.op.loadInput.f32(i32,i32,i32,i8,i32)
declare void @dx.op.storeOutput.f32(i32,i32,i32,i8,float)
declare void @dx.op.discard(i32,i1)
declare float @missing(float) nounwind willreturn memory(none)
declare float @dx.op.unary.f32(i32,float)
declare void @effect()
define void @Main() {
entry:
 %u = call float @dx.op.loadInput.f32(i32 4,i32 8,i32 2,i8 1,i32 undef)
 %test = fcmp ult float %u, 0.0
)" + body + R"(
}
!dx.version = !{!0}
!dx.shaderModel = !{!1}
!dx.entryPoints = !{!2}
!0 = !{i32 1,i32 6}
!1 = !{!"ps",i32 6,i32 6}
!2 = !{ptr @Main,!"Main",!3,)" +
                         (resources.empty() ? "null" : "!10") + R"(,null}
!3 = !{!4,!5,null}
!4 = !{!6}
!5 = !{!7}
!6 = !{i32 8,!"TEXCOORD",i8 9,i8 0,!8,i8 2,i32 3,i8 2,i32 0,i8 0,null}
!7 = !{i32 0,!"SV_Target",i8 9,i8 16,!9,i8 0,i32 2,i8 4,i32 0,i8 0,null}
!8 = !{i32 0,i32 1,i32 2}
!9 = !{i32 0,i32 1}
)";
    return container({{"DXIL", program(assemble(source))}});
}

auto trace(const Bytes& bytes, std::span<const Component> selected = {}) {
    auto a = analyse(bytes, {.outputs = selected});
    if (!a)
        throw std::runtime_error(a.error().message);
    auto& g = a->program->graph;
    auto req = g.output_requirements();
    for (size_t i = 0; i < g.outputs.size(); ++i)
        check(req.at(i) == g.slice(g.outputs[i]).requirements, "Output summary and slice disagree");
    return a->program;
}
const Output& out(const Graph& g, unsigned column, unsigned row = 0) {
    auto* o = g.output({0, row, column});
    check(o, "Missing selected output");
    return *o;
}
bool reaches(const Graph& g, NodeId root, NodeId child) {
    return std::ranges::contains(g.slice(root).nodes, child);
}
NodeId incoming(const Graph& g, NodeId phi, uint32_t pred) {
    auto args = g.operands(phi);
    check(g[phi].kind == Kind::phi, "Lost phi");
    for (size_t i = 0; i < args.size(); i += 2) {
        auto& e = g.edges.at(g[args[i]].index);
        if (e.from == pred && e.to == g[phi].block)
            return args[i + 1];
    }
    throw std::runtime_error("Lost predecessor");
}
void branches() {
    auto p = trace(shader(R"(
 br i1 %test, label %join, label %other
other:
 %pos = fcmp ogt float %u, 1.0
 br i1 %pos, label %write, label %skip
write:
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float 2.0)
 call void @dx.op.discard(i32 82,i1 %test)
 br label %merge
skip:
 br label %merge
merge:
 br label %join
join:
 %choice = phi float [ %u, %entry ], [ -0.0, %merge ]
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %choice)
 ret void
)"));
    auto& g = p->graph;
    auto& r = out(g, 0);
    auto args = g.operands(r.value);
    check(g[r.value].kind == Kind::phi && args.size() == 4 && g[args[3]].bits == 0x80000000 &&
              g[args[1]].kind == Kind::input && g[args[1]].index == 8 &&
              g[g.operands(args[1])[1]].bits == 2 && g[g.operands(args[1])[2]].bits == 1 &&
              g[g.operands(args[1])[3]].kind == Kind::unused,
          "Phi values and signature coordinates");
    auto cond = g.operands(args[0])[1];
    check(g.instructions.at(g[cond].index).predicate == "ult" &&
              g.edges.at(g[args[0]].index).test == Edge::Test::when_true &&
              g.edges.at(g[args[2]].index).test == Edge::Test::jump && reaches(g, args[2], cond) &&
              g[r.written].bits == 1 && g[g.blocks.back().guard].bits == 1,
          "Incoming edge guards");
    auto& d = g.discards.at(0);
    auto nested = g.operands(g.operands(d.guard).front())[1];
    check(reaches(g, d.guard, cond) && reaches(g, d.guard, nested) &&
              !reaches(g, r.value, nested) && reaches(g, out(g, 1).written, nested) &&
              reaches(g, r.visible, d.effective) && g[out(g, 2).value].kind == Kind::unwritten &&
              !g[out(g, 2).written].bits,
          "Nested diamond or discard coverage");
}

void switches() {
    auto p = trace(shader(R"(
 %row = fptoui float %u to i32
 %bad = call float @missing(float %u)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %bad)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %u)
 switch i32 %row, label %other [i32 2, label %pair i32 5, label %pair]
pair:
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float 1.0)
 ret void
other:
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 %row,i8 1,float %u)
 ret void
)"));
    auto& g = p->graph;
    auto cases = g.operands(g.blocks[1].guard);
    auto def = g.operands(g.edges.at(0).guard);
    check(cases.size() == 2 && g[g.operands(cases[0])[2]].bits == 2 &&
              g[g.operands(cases[1])[2]].bits == 5 && def.size() == 4 && g[def[2]].bits == 2 &&
              g[def[3]].bits == 5 && g.edges[0].test == Edge::Test::otherwise,
          "Switch parallel edges or default");
    auto& red = out(g, 0);
    check(g.writes.size() == 4 && !g.slice(g.writes[0].value).complete() &&
              g[red.value].kind == Kind::phi && g.slice(red.value).complete() &&
              g[red.written].bits == 1,
          "Overwritten unsupported write reached final value");
    for (unsigned i : {0, 1}) {
        auto& green = out(g, 1, i);
        auto paths = g.operands(green.written);
        check(paths.size() == 4 && g[paths[3]].kind == Kind::any &&
                  reaches(g, green.value, def[1]) &&
                  g[g.operands(g.operands(paths[3])[0])[1]].bits == i,
              "Conditional dynamic row");
    }
}

void selection() {
    auto bytes = shader(R"(
 %bad = call float @missing(float %u)
 %a = insertelement <2 x float> poison, float %bad, i32 0
 %b = insertelement <2 x float> %a, float %u, i32 1
 %c = shufflevector <2 x float> %b, <2 x float> poison, <2 x i32> <i32 1, i32 0>
 %v = fadd <2 x float> %c, <float 2.0, float 3.0>
 %r = extractelement <2 x float> %v, i32 0
 %g = select i1 %test, float %r, float %bad
 %i = fptosi float %r to i32
 %j = add nuw nsw i32 %i, 1
 %k = ashr exact i32 %j, 2
 %f = bitcast i32 %k to float
 %agg = insertvalue {float,float} undef, float %f, 1
 %b2 = extractvalue {float,float} %agg, 1
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %r)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %g)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 2,float %b2)
 ret void
)");
    auto p = trace(bytes);
    auto& g = p->graph;
    auto r = out(g, 0).value, green = out(g, 1).value, blue = out(g, 2).value;
    auto k = g.operands(blue).front(), j = g.operands(k).front();
    check(g.slice(r).complete() && !g.slice(green).complete() && g.slice(blue).complete() &&
              g[green].kind == Kind::select && g.operands(green)[1] == r &&
              g[g.operands(r)[1]].bits == 0x40000000 && g[k].exact && g[j].nuw && g[j].nsw &&
              g.instructions.at(g[k].index).opcode == "ashr",
          "Lane-specific slicing or numeric flags");
    Component selected[] = {{0, 0, 2}};
    auto subset = trace(bytes, selected);
    check(subset->graph.outputs.size() == 1 && subset->graph.writes.size() == 1 &&
              subset->issues.empty() && !subset->graph.output({0, 0, 0}),
          "Retained unrequested slices");
    selected[0].column = 4;
    auto missing = analyse(bytes, {.outputs = selected});
    check(!missing && missing.error().kind == Failure::mismatch, "Invalid output selection");
}
void counted_loop() {
    auto loop = [](std::string effect) {
        return trace(shader(R"(
 br label %loop
loop:
 %i = phi i32 [ 0, %entry ], [ %step, %loop ]
 %acc = phi float [ %u, %entry ], [ %next, %loop ]
 %next = fadd float %acc, 1.0
)" + effect + R"(
 %step = add nuw nsw i32 %i, 1
 %done = icmp eq i32 %step, 3
 br i1 %done, label %end, label %loop
end:
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %next)
 ret void
)"));
    };
    auto p = loop("");
    auto& g = p->graph;
    auto next = out(g, 0).value;
    auto acc = g.operands(next).front();
    auto args = g.operands(acc);
    check(g.blocks.at(g[acc].block).trip_count == 3 && g[acc].kind == Kind::phi &&
              args.size() == 4 && g[args[1]].kind == Kind::input && args[3] == next &&
              g.edges.at(g[args[2]].index).test == Edge::Test::when_false &&
              g.slice(out(g, 0)).complete(),
          "Lost fixed-trip recurrence");
    auto effect = loop("call void @dx.op.discard(i32 82,i1 %test)");
    auto& h = effect->graph;
    auto events = h.events();
    check(h.blocks.at(1).trip_count == 3 && h.slice(h.discarded).complete() &&
              h.slice(out(h, 0)).complete() &&
              h[h.discards.at(0).effective].kind == Kind::occurred &&
              events.at(0).type == Event::Type::discard && events[0].block == 1 &&
              events.at(1).type == Event::Type::write && events[1].block == 2,
          "Lost per-visit discard or output order");
    auto unknown = loop("call void @effect()");
    auto& u = unknown->graph;
    check(!u.slice(out(u, 0)).complete() && !u.slice(u.discarded).complete() &&
              u.events().at(0).type == Event::Type::unknown,
          "Loop hid unknown effects");
}
void cycles() {
    auto p = trace(shader(R"(
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 2,float %u)
 br label %loop
loop:
 %acc = phi float [ %u, %entry ], [ %next, %loop ]
 %next = fadd float %acc, 1.0
 %exit = fcmp oge float %next, 8.0
 br i1 %exit, label %end, label %loop
end:
 call void @dx.op.discard(i32 82,i1 true)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %next)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %u)
 ret void
)"));
    auto& g = p->graph;
    auto next = out(g, 0).value;
    auto acc = g.operands(next).front();
    auto incoming = g.operands(acc);
    check(g.blocks.at(1).cycle == Block::Cycle::natural && g[acc].kind == Kind::phi &&
              incoming.size() == 4 && incoming[3] == next &&
              g.edges.at(g[incoming[2]].index).test == Edge::Test::when_false &&
              g.slice(next).complete() && g.slice(out(g, 1).value).complete() &&
              g.slice(out(g, 1).written).complete() &&
              (g.slice(g.returned).requirements.conditions & Requirements::termination) &&
              reaches(g, out(g, 1).visible, next),
          "Loop recurrence and normal exit");
    check(g.slice(g.discarded).complete() && reaches(g, g.discards.at(0).guard, next),
          "Post-loop discard lost the exit condition");
    check(out(g, 2).value == out(g, 1).value && g.slice(out(g, 2).written).complete() &&
              g[out(g, 3).value].kind == Kind::unwritten,
          "Unmodified output acquired a loop-carried dependency");
    auto bypass = trace(shader(R"(
 br i1 %test, label %forever, label %done
forever:
 br label %forever
done:
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float 1.0)
 ret void
)"));
    auto& b = bypass->graph;
    check(reaches(b, out(b, 0).written, b.edges.at(1).guard) &&
              (b.slice(b.returned).requirements.conditions & Requirements::termination),
          "Normal exit bypassing an infinite loop became unconditional");
    auto forever = trace(shader(R"(
 br label %again
again:
 br label %again
)"));
    auto& f = forever->graph;
    check(!f.slice(f.returned).complete() &&
              (f.slice(f.returned).requirements.conditions & Requirements::termination),
          "Infinite loop acquired a normal return");
    auto irreducible = trace(shader(R"(
 br i1 %test, label %a, label %b
a:
 br label %b
b:
 br i1 %test, label %a, label %end
end:
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %u)
 ret void
)"));
    auto& h = irreducible->graph;
    check(h.blocks.at(1).cycle == Block::Cycle::irreducible &&
              !h.slice(out(h, 0).visible).complete(),
          "Unresolved irreducible cycle");
}

void sequential_loops() {
    auto p = trace(shader(R"(
 %n = fptosi float %u to i32
 br label %first
first:
 %i = phi i32 [ 0, %entry ], [ %step, %write ]
 %more = icmp slt i32 %i, %n
 br i1 %more, label %write, label %second
write:
 %f = sitofp i32 %i to float
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %f)
 %step = add i32 %i, 1
 br label %first
second:
 %j = phi i32 [ %i, %first ], [ %prev, %second ]
 %prev = sub i32 %j, 1
 %again = icmp sgt i32 %prev, 0
 br i1 %again, label %second, label %done
done:
 %result = sitofp i32 %prev to float
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %result)
 ret void
)"));
    auto& g = p->graph;
    auto& a = out(g, 0);
    auto& b = out(g, 1);
    auto choices = g.operands(a.value);
    auto prev = g.operands(b.value)[0];
    auto j = g.operands(prev)[0];
    auto i = g.operands(j)[1];
    check(g.loops.size() == 2 && g.slice(a).complete() && g.slice(b).complete() &&
              g[a.value].kind == Kind::phi && choices.size() == 4 &&
              g[choices[1]].kind == Kind::unwritten && choices[3] == g.writes.at(0).value &&
              g.operands(choices[3])[0] == i && g[j].block != g[i].block &&
              g.operands(j)[3] == prev &&
              g.edges.at(g[g.operands(j)[0]].index).from == g[i].block &&
              reaches(g, a.written, prev) && reaches(g, b.written, i),
          "Lost zero-body path, carried write or exit value between loops");
}
void nested_exits() {
    auto p = trace(shader(R"(
 %a = alloca [1 x float]
 store float 0.0, ptr %a
 br label %outer
outer:
 %i = phi i32 [1, %entry], [%next, %join]
 br label %inner
inner:
 %j = phi i32 [0, %outer], [%step, %body]
 %key = select i1 %test, i32 %j, i32 9
 switch i32 %key, label %body [ i32 1, label %join ]
body:
 %old = load float, ptr %a
 %value = fadd float %old, 1.0
 store float %value, ptr %a
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 2,float %value)
 %kill = icmp eq i32 %j, 1
 call void @dx.op.discard(i32 82,i1 %kill)
 %step = add i32 %j, 1
 %more = icmp ult i32 %step, %i
 br i1 %more, label %inner, label %join
join:
 %result = phi i32 [%j, %inner], [%step, %body]
 %next = add i32 %i, 1
 %again = icmp ule i32 %next, 3
 br i1 %again, label %outer, label %done
done:
 %f = uitofp i32 %result to float
 %final = load float, ptr %a
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %f)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %final)
 ret void
)"));
    auto& g = p->graph;
    auto& outer = g.loops.at(0);
    auto& inner = g.loops.at(1);
    auto arg = [&](NodeId id, unsigned i) { return g.operands(id)[i]; };
    auto from = [&](NodeId id, uint32_t b) { return incoming(g, id, b); };
    auto edge = [&](uint32_t block, Edge::Test test) -> const Edge& {
        auto it = std::ranges::find_if(g.edges,
                                       [&](auto& e) { return e.from == block && e.test == test; });
        check(it != g.edges.end(), "Missing exit edge");
        return *it;
    };
    auto& stop = edge(inner.header, Edge::Test::case_value);
    auto& finish = edge(inner.latch, Edge::Test::when_false);
    auto result = arg(out(g, 0).value, 0);
    auto j = from(result, inner.header), step = from(result, inner.latch);
    auto more = arg(finish.guard, 1), i = arg(more, 1);
    auto key = arg(stop.guard, 1);
    check(outer.parent == UINT32_MAX && inner.parent == 0 && inner.exiting == UINT32_MAX &&
              g.in_loop(inner.latch, 0) && !g.in_loop(outer.header, 1) &&
              g.blocks[outer.header].trip_count == 3 && !g.blocks[inner.header].trip_count &&
              stop.to == outer.latch && finish.to == outer.latch &&
              edge(inner.latch, Edge::Test::when_true).to == inner.header && arg(more, 0) == step &&
              g.instructions.at(g[more].index).predicate == "ult" && arg(step, 0) == j &&
              from(j, inner.latch) == step && arg(key, 1) == j && g[key].kind == Kind::select,
          "Lost break, reentry or exit-specific phi");
    auto carried = arg(out(g, 1).value, 0);
    auto before = from(carried, inner.header), update = from(carried, inner.latch);
    auto value = arg(update, 0), initial = from(before, outer.header);
    auto reg = out(g, 2).value;
    auto& kill = g.discards.at(0);
    check(g.slice(out(g, 1)).complete() && g.slice(g.discarded).complete() &&
              from(initial, outer.latch) == carried && from(before, inner.latch) == update &&
              arg(arg(value, 0), 0) == before && from(reg, inner.latch) == value &&
              from(from(from(reg, inner.header), outer.header), outer.latch) == reg &&
              arg(kill.predicate, 0) == j && g[kill.effective].kind == Kind::occurred &&
              reaches(g, kill.guard, key) && reaches(g, out(g, 2).visible, kill.effective),
          "Lost outer carry, inner write or conditional kill");
    // Replay the two paths. Without the break, visit 1 + 2 + 3 times
    // and kill on the second visit in each of the last two inner loops.
    for (bool stop_early : {false, true}) {
        unsigned visits = 0, kills = 0;
        uint64_t last = 0;
        for (auto n = g[from(i, g.entry)].bits; n <= 3; ++n) {
            auto k = g[from(j, outer.header)].bits;
            for (;;) {
                if ((stop_early ? k : g[arg(key, 2)].bits) == g[arg(stop.guard, 2)].bits)
                    break;
                ++visits;
                kills += k == g[arg(kill.predicate, 1)].bits;
                k += g[arg(step, 1)].bits;
                if (k >= n)
                    break;
            }
            last = k;
        }
        check(stop_early ? visits == 3 && !kills && last == 1
                         : visits == 6 && kills == 2 && last == 3,
              "Incorrect nested visit sequence");
    }
}
void effects() {
    auto p = trace(shader(R"(
 %slot = alloca float
 store float %u, ptr %slot
 %v = load float, ptr %slot
 %other = alloca float
 %ptr = select i1 %test, ptr %slot, ptr %other
 %unknown = load float, ptr %ptr
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %v)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %unknown)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 2,float %u)
 ret void
)"));
    auto& g = p->graph;
    check(g.slice(out(g, 0).value).complete() && reaches(g, out(g, 0).value, out(g, 2).value),
          "Proven same-block scalar store");
    check(!g.slice(out(g, 1)).complete() && g.slice(out(g, 2)).complete() &&
              reaches(g, out(g, 1).value, out(g, 2).value),
          "May-alias load contaminated sibling");
    auto effect = trace(shader(R"(
 call void @effect()
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %u)
 ret void
)"));
    auto& h = effect->graph;
    check(h.slice(out(h, 0).value).complete() && !h.slice(out(h, 0).visible).complete() &&
              !h.slice(h.discarded).complete() && !h.slice(out(h, 0)).complete(),
          "Unknown call with unused result lost");
}
void vectors() {
    auto p = trace(shader(R"(
 %i = zext i1 %test to i32
 %packed = bitcast i32 %i to <2 x half>
 %lane = extractelement <2 x half> %packed, i32 1
 %f = fpext half %lane to float
 %bad = call float @missing(float %u)
 %v = insertelement <4 x float> zeroinitializer, float %bad, i32 3
 %a = insertelement <4 x float> %v, float %f, i32 %i
 %selected = extractelement <4 x float> %a, i32 %i
 %valid = extractelement <4 x float> %a, i32 1
 %other = extractelement <4 x float> %a, i32 3
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %valid)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 2,float %other)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %selected)
 ret void
)"));
    auto& g = p->graph;
    auto root = out(g, 0).value;
    auto vector = g.operands(root)[0];
    auto lane = out(g, 1).value;
    check(g.slice(lane).complete() && !g.slice(out(g, 2).value).complete() && g[lane].lane == 1 &&
              g.instructions.at(g[lane].index).lanes == 4 &&
              g.operands(lane)[2] == g.operands(root)[1],
          "Dynamic insert retained unrelated lanes");
    check(g.slice(root).complete() && g[vector].kind == Kind::vector && g[vector].count == 4 &&
              g.operands(vector)[1] == lane && g[g.operands(vector)[3]].kind == Kind::unused &&
              reaches(g, vector, g.operands(root)[1]),
          "Dynamic index range or packed bitcast");
}

void numerical_flags() {
    auto p = trace(shader(R"(
 %i = fptoui float %u to i32
 %small = trunc nuw nsw i32 %i to i16
 %wide = zext nneg i16 %small to i32
 %bits = or disjoint i32 %wide, 65536
 %cmp = icmp samesign ult i32 %bits, 90000
 %choice = select i1 %cmp, float %u, float -0.0
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %choice)
 ret void
)"));
    auto& g = p->graph;
    auto choice = out(g, 0).value;
    auto cmp = g.operands(choice)[0], bits = g.operands(cmp)[0];
    auto wide = g.operands(bits)[0], small = g.operands(wide)[0];
    auto& i16 = g.types.at(g[small].type);
    auto& fp = g.types.at(g[choice].type);
    check(g[cmp].same_sign && g[bits].disjoint && g[wide].nonnegative && g[small].nuw &&
              g[small].nsw && g.instructions.at(g[cmp].index).predicate == "ult",
          "Missing integer poison or comparison flags");
    check(i16.scalar == ValueType::Scalar::integer && i16.bits == 16 && i16.lanes == 1 &&
              fp.scalar == ValueType::Scalar::floating && fp.bits == 32 &&
              g[g.operands(choice)[2]].bits == 0x80000000,
          "Missing scalar type or signed zero");
}
void tables() {
    auto p = trace(shader(R"(
 %a = alloca [2 x float]
 %b = getelementptr [2 x float], ptr %a, i32 0, i32 1
 store float 0.0, ptr %a
 store float %u, ptr %a
 %dx = call float @dx.op.unary.f32(i32 83, float %u)
 store float %dx, ptr %b
 %index = zext i1 %test to i32
 %ptr = getelementptr [2 x float], ptr %a, i32 0, i32 %index
 %v = load float, ptr %ptr
 %fixed = load float, ptr %a
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %v)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %fixed)
 ret void
)"));
    auto& g = p->graph;
    auto v = out(g, 0).value;
    auto table = g.operands(v)[0];
    auto lanes = g.operands(table);
    check(p->issues.empty() && g[v].kind == Kind::lookup && g[table].kind == Kind::table &&
              lanes.size() == 2 && g[lanes[0]].kind == Kind::input && g[lanes[1]].dxil == 83 &&
              g.operands(lanes[1])[0] == lanes[0] && !reaches(g, out(g, 1).value, lanes[1]) &&
              g.instructions.at(g[g.operands(v)[1]].index).opcode == "zext",
          "Private lookup, derivative or fixed slice");
    auto before = trace(shader(R"(
 %a = alloca [2 x float]
 %b = getelementptr [2 x float], ptr %a, i32 0, i32 1
 store float 0.0, ptr %a
 store float %u, ptr %b
 %v = load float, ptr %b
 store float 1.0, ptr %b
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %v)
 ret void
)"));
    auto& h = before->graph;
    auto load = out(h, 0).value, store = h.operands(load)[0];
    check(h.slice(load).complete() && h[store].kind == Kind::definition &&
              h[store].site < h[load].site && h[h.operands(store)[0]].kind == Kind::input,
          "Forwarded a later write");
}
void snapshots() {
    auto p = trace(shader(R"(
 %a = alloca [2 x float]
 %b = getelementptr [2 x float], ptr %a, i32 0, i32 1
 br i1 %test, label %skip, label %init
skip:
 br label %init
init:
 %field = phi float [ undef, %skip ], [ %u, %entry ]
 store float %field, ptr %a
 store float 1.0, ptr %b
 br label %last
read:
 %i = bitcast float %u to i32
 %ptr = getelementptr inbounds [2 x float], ptr %a, i32 0, i32 %i
 %v = load float, ptr %ptr
 %fixed = load float, ptr %b
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %v)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %fixed)
 ret void
last:
 store float -0.0, ptr %b
 br label %read
)"));
    auto& g = p->graph;
    auto v = out(g, 0).value, fixed = out(g, 1).value;
    auto table = g.operands(v)[0];
    auto lanes = g.operands(table);
    auto s = g.slice(v);
    check(s.complete() && g[v].inbounds && g.index_bits == 32 && lanes.size() == 2 &&
              g[lanes[0]].kind == Kind::phi && g[lanes[1]].bits == 0x80000000 &&
              g.definitions.at(g[table].index + 1) > g[v].site &&
              s.requirements.conditions == (Requirements::bounds | Requirements::undefined) &&
              g[fixed].lane == 1 && NodeId(g[fixed].index) == table &&
              g.operands(fixed)[0] == lanes[1] && !g.slice(fixed).requirements.conditions,
          "Lost reaching definition, guard or array validity");
    for (std::string index : {"2", "3", "-1", "%bad"}) {
        auto bad = trace(shader(R"(
 %a = alloca [2 x float]
 %b = getelementptr [2 x float], ptr %a, i32 0, i32 1
 store float 0.0, ptr %a
 store float 1.0, ptr %b
 %bad = select i1 %test, i32 2, i32 3
 %p = getelementptr inbounds [2 x float], ptr %a, i32 0, i32 )" +
                                index + R"(
 %v = load float, ptr %p
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %v)
 ret void
)"));
        auto invalid = bad->graph.slice(out(bad->graph, 0));
        check(!invalid.complete() &&
                  (invalid.requirements.conditions & Requirements::invalid_access),
              "Invalid array access accepted");
    }
    for (std::string extra :
         {"", "store float 1.0, ptr %a",
          "%alias = select i1 %test, ptr %a, ptr %b\n store float %u, ptr %alias"}) {
        auto bad = trace(shader(R"(
 %a = alloca [2 x float]
 %b = getelementptr [2 x float], ptr %a, i32 0, i32 1
 store float %u, ptr %b
)" + extra + R"(
 br i1 %test, label %write, label %read
write:
 store float 0.0, ptr %a
 br label %read
read:
 %v = load float, ptr %a
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %v)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %u)
 ret void
)"));
        auto& h = bad->graph;
        auto load = out(h, 0).value;
        auto s = h.slice(load);
        check(h.slice(out(h, 1)).complete(), "Unrelated memory issue");
        if (extra.starts_with("%alias")) {
            check(!s.complete(), "Forwarded through an escaping alias");
            continue;
        }
        auto join = h.operands(load)[0];
        auto args = h.operands(join);
        check(s.complete() && h[join].kind == Kind::phi && args.size() == 4 &&
                  h.edges.at(h[args[0]].index).test == Edge::Test::when_false &&
                  h[args[3]].kind == Kind::definition && h[h.operands(args[3])[0]].bits == 0 &&
                  (extra.empty() ? h[args[1]].kind == Kind::undefined &&
                                       s.requirements.conditions == Requirements::undefined
                                 : h[h.operands(args[1])[0]].bits == 0x3f800000 &&
                                       !s.requirements.conditions),
              "Lost skipped or conditional initialization");
    }
}
void mutable_arrays() {
    for (std::string index : {"%i", "2"}) {
        auto p = trace(shader(R"(
 %a = alloca [2 x float]
 %b = getelementptr [2 x float], ptr %a, i32 0, i32 1
 store float 1.0, ptr %a
 store float 2.0, ptr %b
 %i = bitcast float %u to i32
 %ptr = getelementptr inbounds [2 x float], ptr %a, i32 0, i32 )" +
                              index + R"(
 store float %u, ptr %ptr
 %first = load float, ptr %a
 store float 3.0, ptr %a
 %second = load float, ptr %a
 %other = load float, ptr %b
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %first)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %second)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 2,float %other)
 ret void
)"));
        auto& g = p->graph;
        auto arg = [&](NodeId id, unsigned i) { return g.operands(id)[i]; };
        auto first = out(g, 0).value, second = out(g, 1).value, other = out(g, 2).value;
        auto x = arg(first, 0), y = arg(other, 0), write = arg(x, 0);
        auto s = g.slice(first);
        check(
            s.complete() == (index == "%i") && (s.requirements.conditions & Requirements::bounds) &&
                bool(s.requirements.conditions & Requirements::invalid_access) == (index == "2") &&
                g[x].kind == Kind::update && g[x].lane == 0 && g[y].kind == Kind::update &&
                g[y].lane == 1 && arg(y, 0) == write && g[write].kind == Kind::definition &&
                g[write].inbounds && g[write].index == g[first].index &&
                g[arg(write, 0)].kind == Kind::input && g[arg(arg(x, 1), 0)].bits == 0x3f800000 &&
                g[arg(arg(y, 1), 0)].bits == 0x40000000 && !reaches(g, second, write) &&
                g[arg(arg(second, 0), 0)].bits == 0x40400000,
            "Lost indexed update, bounds or overwritten lane");
    }
    auto p = trace(shader(R"(
 %a = alloca [2 x float]
 %b = getelementptr [2 x float], ptr %a, i32 0, i32 1
 store float 1.0, ptr %a
 br label %loop
loop:
 %i = phi i32 [0, %entry], [%next, %loop]
 %prior = load float, ptr %a
 %sum = fadd float %prior, %u
 store float %sum, ptr %a
 store float %prior, ptr %b
 %ptr = getelementptr [2 x float], ptr %a, i32 0, i32 %i
 %chosen = load float, ptr %ptr
 %next = add i32 %i, 1
 %again = icmp ult i32 %next, 2
 br i1 %again, label %loop, label %done
done:
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %chosen)
 ret void
)"));
    auto& g = p->graph;
    auto root = out(g, 0).value;
    auto state = g.operands(g.operands(root)[0]);
    auto prior = g.operands(state[1])[0], sum = g.operands(state[0])[0];
    auto carry = g.operands(prior)[0];
    auto events = g.events();
    check(g.slice(root).complete() &&
              !(g.slice(root).requirements.conditions & Requirements::undefined) &&
              g.blocks.at(1).trip_count == 2 && g[prior].kind == Kind::lookup &&
              g[carry].kind == Kind::phi && g.operands(carry)[3] == state[0] &&
              g[g.operands(g.operands(carry)[1])[0]].bits == 0x3f800000 &&
              g.operands(sum)[0] == prior && events.at(1).type == Event::Type::lookup &&
              events.at(2).index == uint32_t(state[0]) &&
              events.at(3).index == uint32_t(state[1]) && events.at(4).index == uint32_t(root),
          "Second visit must read the first sum, then rebuild the selected table");
}
void depth() {
    std::string body = "%v0 = fmul float %u, %u\n";
    for (unsigned i = 1; i <= 300; ++i)
        body += "%v" + std::to_string(i) + " = fsub float %v" + std::to_string(i - 1) + ", %v0\n";
    auto p = trace(shader(body + R"(
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %v300)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %v0)
 ret void
)"));
    auto& g = p->graph;
    auto first = out(g, 1).value, last = out(g, 0).value;
    auto uses = g.uses();
    check(g.slice(last).nodes.size() > 300 && g.slice(first).nodes.size() < 10 &&
              g.operands(last)[1] == first && uses.at(uint32_t(first)).size() == 301 &&
              uses.at(uint32_t(g.operands(first)[0])).at(1).operand == 1,
          "Lost sharing, operand order or shallow slice after a deep query");
}

constexpr auto resources = R"(
%dx.types.Handle = type { ptr }
%dx.types.ResRet.f32 = type { float,float,float,float,i32 }
%dx.types.CBufRet.f32 = type { float,float,float,float }
declare %dx.types.Handle @dx.op.createHandle(i32,i8,i32,i32,i1)
declare %dx.types.ResRet.f32 @dx.op.sample.f32(i32,%dx.types.Handle,%dx.types.Handle,float,float,float,float,i32,i32,i32,float)
declare %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32,%dx.types.Handle,i32)
declare float @dx.op.cbufferLoad.f32(i32,%dx.types.Handle,i32,i32)
declare %dx.types.ResRet.f32 @dx.op.rawBufferLoad.f32(i32,%dx.types.Handle,i32,i32,i8,i32)
!dx.resources = !{!10}
!10 = !{!11,null,!12,!13}
!11 = !{!14,!18,!19}
!12 = !{!15}
!13 = !{!16}
!14 = !{i32 0,ptr undef,!"t",i32 0,i32 4,i32 2,i32 2,i32 0,!17}
!15 = !{i32 0,ptr undef,!"cb",i32 0,i32 3,i32 1,i32 256,null}
!16 = !{i32 0,ptr undef,!"s",i32 0,i32 3,i32 2,i32 0,null}
!17 = !{i32 0,i32 9}
!18 = !{i32 1,ptr undef,!"raw",i32 0,i32 6,i32 1,i32 11,i32 0,null}
!19 = !{i32 2,ptr undef,!"structured",i32 0,i32 7,i32 2,i32 12,i32 0,!20}
!20 = !{i32 1,i32 32}
)";
void repeated_sample() {
    auto p = trace(shader(R"(
 %texture = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 0,i32 4,i1 false)
 %sampler = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 3,i32 0,i32 3,i1 false)
 %count = fptoui float %u to i32
 %zero = icmp eq i32 %count, 0
 br i1 %zero, label %end, label %loop
loop:
 %i = phi i32 [ 0, %entry ], [ %step, %latch ]
 %x = phi float [ 2.0, %entry ], [ %y, %latch ]
 %y = phi float [ 5.0, %entry ], [ %x, %latch ]
 %sum = phi float [ 0.0, %entry ], [ %next, %latch ]
 %coord = uitofp i32 %i to float
 %sample = call %dx.types.ResRet.f32 @dx.op.sample.f32(i32 60,%dx.types.Handle %texture,%dx.types.Handle %sampler,float %coord,float %x,float undef,float undef,i32 undef,i32 undef,i32 undef,float undef)
 %red = extractvalue %dx.types.ResRet.f32 %sample,0
 %update = fadd float %sum, %red
 %skip = icmp eq i32 %i, 1
 br i1 %skip, label %latch, label %accept
accept:
 br label %latch
latch:
 %next = phi float [ %sum, %loop ], [ %update, %accept ]
 %step = add i32 %i, 1
 %more = icmp ult i32 %step, %count
 br i1 %more, label %loop, label %end
end:
 %final = phi float [ -1.0, %entry ], [ %next, %latch ]
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %final)
 ret void
)",
                          resources));
    // Replay just this recurrence with a supplied sample response u+v.
    auto& g = p->graph;
    auto& loop = g.loops.at(0);
    auto root = out(g, 0).value;
    auto sample = p->samples.at(0).node;
    auto arg = [&](NodeId id, size_t i) { return g.operands(id)[i]; };
    auto edge = [&](uint32_t block, bool taken) -> const Edge& {
        auto test = taken ? Edge::Test::when_true : Edge::Test::when_false;
        auto e = std::ranges::find_if(g.edges,
                                      [&](auto& e) { return e.from == block && e.test == test; });
        check(e != g.edges.end(), "Missing conditional edge");
        return *e;
    };
    auto from = [&](NodeId phi, uint32_t pred) { return incoming(g, phi, pred); };
    auto number = [&](NodeId id) {
        check(g[id].kind == Kind::constant, "Expected initial value");
        return std::bit_cast<float>(uint32_t(g[id].bits));
    };
    auto index = arg(arg(sample, 2), 0), x = arg(sample, 3), y = from(x, loop.latch);
    auto next = from(root, loop.latch), sum = from(next, loop.header);
    auto& skip = edge(loop.header, true);
    auto& take = edge(loop.header, false);
    auto update = from(next, take.to), red = arg(update, 1);
    auto more = arg(edge(loop.latch, true).guard, 1), step = arg(more, 0);
    auto zero = arg(edge(g.entry, true).guard, 1);
    check(g.slice(out(g, 0)).complete() && p->samples.size() == 1 && loop.latch == loop.exiting &&
              g[g.blocks[loop.header].guard].kind == Kind::visit &&
              g.blocks[g[root].block].returns && g[sample].block == loop.header &&
              from(y, loop.latch) == x && from(sum, loop.latch) == next && arg(update, 0) == sum &&
              g[red].kind == Kind::projection && g[red].index == 0 && arg(red, 0) == sample &&
              g.instructions.at(g[update].index).opcode == "fadd" &&
              from(index, loop.latch) == step && arg(step, 0) == index &&
              g.instructions.at(g[step].index).opcode == "add" &&
              g.instructions.at(g[more].index).predicate == "ult" && arg(more, 1) == arg(zero, 0) &&
              arg(arg(skip.guard, 1), 0) == index && skip.to == loop.latch &&
              edge(loop.latch, true).to == loop.header &&
              edge(loop.latch, false).to == g[root].block,
          "Recurrence transition, sample or exit mismatch");
    auto replay = [&](unsigned count) {
        auto& first = edge(g.entry, count == g[arg(zero, 1)].bits);
        if (first.to == g[root].block)
            return number(from(root, g.entry));
        check(first.to == loop.header, "Lost bypass");
        auto i = g[from(index, g.entry)].bits;
        auto u = number(from(x, g.entry)), v = number(from(y, g.entry)),
             acc = number(from(sum, g.entry));
        for (unsigned visit = 0; visit < 4; ++visit) {
            auto payload = float(i) + u;
            if (i != g[arg(arg(skip.guard, 1), 1)].bits)
                acc += payload;
            i += g[arg(step, 1)].bits;
            if (i >= count)
                return acc;
            std::swap(u, v); // Both incoming values read the preceding visit.
        }
        throw std::runtime_error("Unexpected loop continuation");
    };
    check(replay(0) == -1 && replay(1) == 2 && replay(2) == 2 && replay(3) == 6 && replay(4) == 14,
          "Incorrect zero, single or multiple visit result");
}
void texture_effects() {
    std::string declarations = R"(
%dx.types.Handle = type { ptr }
%dx.types.SamplePos = type {float,float}
declare %dx.types.Handle @dx.op.createHandle(i32,i8,i32,i32,i1)
declare %dx.types.SamplePos @dx.op.texture2DMSGetSamplePosition(i32,%dx.types.Handle,i32)
declare float @dx.op.legacyF16ToF32(i32,i32)
declare i32 @dx.op.legacyF32ToF16(i32,float)
declare void @dx.op.textureStore.i32(i32,%dx.types.Handle,i32,i32,i32,i32,i32,i32,i32,i8)
!dx.resources = !{!10}
!10 = !{!11,!12,null,null}
!11 = !{!13}
!12 = !{!14}
!13 = !{i32 0,ptr undef,!"ms",i32 0,i32 4,i32 1,i32 3,i32 4,!15}
!14 = !{i32 0,ptr undef,!"dst",i32 0,i32 1,i32 1,i32 2,i1 false,i1 false,i1 false,!16}
!15 = !{i32 0,i32 9}
!16 = !{i32 0,i32 5}
)";
    std::string body = R"(
 %src = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 0,i32 4,i1 false)
 %dst = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 1,i32 0,i32 1,i1 false)
 %pos = call %dx.types.SamplePos @dx.op.texture2DMSGetSamplePosition(i32 75,%dx.types.Handle %src,i32 3)
 %y = extractvalue %dx.types.SamplePos %pos,1
 %half = call i32 @dx.op.legacyF32ToF16(i32 130,float %y)
 %f = call float @dx.op.legacyF16ToF32(i32 131,i32 %half)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %f)
 br i1 %test,label %store,label %exit
store:
 call void @dx.op.textureStore.i32(i32 67,%dx.types.Handle %dst,i32 4,i32 7,i32 undef,i32 %half,i32 1,i32 2,i32 3,i8 15)
 br label %exit
exit:
 ret void
)";
    auto p = trace(shader(body, declarations));
    auto& g = p->graph;
    auto f = out(g, 0).value, half = g.operands(f)[0], y = g.operands(half)[0],
         pos = g.operands(y)[0];
    check(p->issues.empty() && g[f].dxil == 131 && g[half].dxil == 130 &&
              g[y].kind == Kind::projection && g[y].index == 1 && g[pos].dxil == 75 &&
              g[g.operands(pos)[1]].bits == 3 &&
              g.slice(f).requirements.inputs ==
                  (Requirements::resource | Requirements::sample_pattern) &&
              !g.slice(f).requirements.conditions,
          "Lost sample position, projection or legacy conversion");
    auto id = g.stores.at(0).node;
    auto args = g.operands(id);
    auto effect = g.slice(id);
    check(g[id].kind == Kind::store && g[id].dxil == 67 && args.size() == 9 &&
              args[0] == p->handles.at(1).node && g[args[1]].bits == 4 && g[args[2]].bits == 7 &&
              g[args[3]].kind == Kind::unused && args[4] == half && g[args[8]].bits == 15 &&
              effect.complete() && (effect.requirements.inputs & Requirements::signature) &&
              !effect.requirements.conditions && g.slice(g.discarded).complete() &&
              !g[g.discarded].bits,
          "Lost guarded store payload or introduced discard");
    for (auto [from, to] : {std::pair{"i32 75,", "i32 76,"},
                            {"i32 130,", "i32 131,"},
                            {"i32 131,", "i32 130,"},
                            {"i8 15)", "i8 3)"}}) {
        auto bad = body;
        bad.replace(bad.find(from), std::string_view(from).size(), to);
        check(!analyse(shader(bad, declarations)), "Accepted malformed operation");
    }
    auto interrupted = [&](std::string call) {
        auto mixed = body;
        mixed.insert(mixed.find(" call void @dx.op.textureStore"), call + "\n");
        return trace(shader(mixed, declarations));
    };
    auto killed = interrupted(" call void @dx.op.discard(i32 82,i1 true)");
    auto& k = killed->graph;
    check(reaches(k, k.guard(k.stores.at(0).node), k.discards.at(0).effective) &&
              k.events().at(0).type == Event::Type::write &&
              k.events().at(1).type == Event::Type::discard &&
              k.events().at(2).type == Event::Type::store,
          "Missing preceding kill in write guard");
    auto unknown = interrupted(" call void @effect()");
    check(!unknown->graph.slice(unknown->graph.stores.at(0).node).complete(),
          "Unknown continuation lost from resource write");
    body.replace(body.find("67,%dx.types.Handle %dst"), 24, "67,%dx.types.Handle %src");
    auto wrong = trace(shader(body, declarations));
    auto& h = wrong->graph;
    check(!h.slice(h.stores.at(0).node).complete() && h.slice(out(h, 0)).complete() &&
              h.slice(h.discarded).complete(),
          "Wrong UAV class escaped or tainted independent roots");
}
Bytes compute(std::string body, std::string declarations = {}) {
    return container({{"DXIL", program(assemble(R"(
%dx.types.Handle = type { ptr }
)" + declarations + R"(
declare %dx.types.Handle @dx.op.createHandle(i32,i8,i32,i32,i1)
declare i32 @dx.op.threadId.i32(i32,i32)
declare void @dx.op.rawBufferStore.i32(i32,%dx.types.Handle,i32,i32,i32,i32,i32,i32,i8,i32)
define void @Main() {
entry:
 %dst = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 1,i32 0,i32 0,i1 false)
 %x = call i32 @dx.op.threadId.i32(i32 93,i32 0)
)" + body + R"(
 ret void
}
!dx.version = !{!0}
!dx.shaderModel = !{!1}
!dx.entryPoints = !{!2}
!dx.resources = !{!3}
!0 = !{i32 1,i32 6}
!1 = !{!"cs",i32 6,i32 6}
!2 = !{ptr @Main,!"Main",null,!3,!7}
!3 = !{null,!4,null,null}
!4 = !{!5}
!5 = !{i32 0,ptr undef,!"buf",i32 0,i32 0,i32 1,i32 12,i1 false,i1 false,i1 false,!6}
!6 = !{i32 1,i32 16}
!7 = !{i32 4,!8,i32 11,!9}
!8 = !{i32 8,i32 8,i32 1}
!9 = !{i32 32}
)"),
                                       0x50066)}});
}
void stage_effects() {
    auto gs = [](unsigned index) {
        return container({{"DXIL", program(assemble(R"(
declare float @dx.op.loadInput.f32(i32,i32,i32,i8,i32)
declare void @dx.op.storeOutput.f32(i32,i32,i32,i8,float)
declare void @dx.op.emitStream(i32,i8)
declare void @dx.op.cutStream(i32,i8)
define void @Main() {
entry:
 %x = call float @dx.op.loadInput.f32(i32 4,i32 0,i32 0,i8 0,i32 )" +
                                                    std::to_string(index) + R"()
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %x)
 %test = fcmp ult float %x, 0.0
 br i1 %test, label %emit, label %join
emit:
 call void @dx.op.emitStream(i32 97,i8 0)
 br label %join
join:
 call void @dx.op.emitStream(i32 97,i8 0)
 call void @dx.op.cutStream(i32 98,i8 0)
 ret void
}
!dx.version = !{!0}
!dx.shaderModel = !{!1}
!dx.entryPoints = !{!2}
!0 = !{i32 1,i32 6}
!1 = !{!"gs",i32 6,i32 6}
!2 = !{ptr @Main,!"Main",!3,null,!7}
!3 = !{!4,!4,null}
!4 = !{!5}
!5 = !{i32 0,!"TEXCOORD",i8 9,i8 0,!6,i8 2,i32 1,i8 1,i32 0,i8 0,null}
!6 = !{i32 0}
!7 = !{i32 1,!8}
!8 = !{i32 3,i32 2,i32 1,i32 5,i32 1}
)"),
                                           0x20066)}});
    };
    auto p = trace(gs(2));
    auto& g = p->graph;
    auto& first = g.streams.at(0);
    auto& second = g.streams.at(1);
    auto x = first.components.at(0).value;
    auto phi = second.components.at(0).value;
    check(p->geometry->max_vertices == 2 && g.outputs.empty() && g[x].kind == Kind::input &&
              g[g.operands(x)[3]].bits == 2 && g.guard(first.node) != g.guard(second.node) &&
              incoming(g, phi, 0) == x && g[incoming(g, phi, 1)].kind == Kind::unwritten &&
              (g.slice(second.node).requirements.conditions & Requirements::unwritten) &&
              g[g.streams.at(2).node].kind == Kind::cut && !analyse(gs(3)),
          "Geometry emission must invalidate register only on executed path");
    auto c = trace(compute(R"(
 %go = icmp ult i32 %x, 4
 br i1 %go,label %body,label %done
body:
 %i = phi i32 [0,%entry],[%next,%body]
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 %x,i32 4,i32 %i,i32 7,i32 undef,i32 undef,i8 3,i32 4)
 %next = add i32 %i,1
 %more = icmp ult i32 %next,2
 br i1 %more,label %body,label %done
done:
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 2,i32 4,i32 %x,i32 undef,i32 undef,i32 undef,i8 1,i32 4)
)"));
    auto& h = c->graph;
    auto& a = h.stores.at(0);
    auto& b = h.stores.at(1);
    check(c->compute->wave_size == 32 && c->compute->threads[1] == 8 && h.outputs.empty() &&
              h.slice(a.node).complete() && h[a.index].kind == Kind::invocation && a.mask == 3 &&
              a.address == Access::Address::structured && a.stride == 16 && a.alignment == 4 &&
              h[h.operands(a.node)[3]].kind == Kind::phi && !a.byte_offset(h, 0) &&
              h.blocks[h[a.node].block].trip_count == 2 && b.byte_offset(h, 0) == 36 &&
              !b.byte_offset(h, 1) && h.guard(a.node) != h.guard(b.node) &&
              h.operands(b.node)[3] == a.index,
          "Conditional repeated store, address, mask or invocation lost");
}
void cross_invocation() {
    auto atomic = trace(compute(R"(
 %old = call i32 @dx.op.atomicBinOp.i32(i32 78,%dx.types.Handle %dst,i32 0,i32 %x,i32 4,i32 undef,i32 7)
 call i32 @dx.op.atomicCompareExchange.i32(i32 79,%dx.types.Handle %dst,i32 2,i32 8,i32 undef,i32 5,i32 9)
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 %x,i32 0,i32 %old,i32 undef,i32 undef,i32 undef,i8 1,i32 4)
)",
                                R"(
declare i32 @dx.op.atomicBinOp.i32(i32,%dx.types.Handle,i32,i32,i32,i32,i32)
declare i32 @dx.op.atomicCompareExchange.i32(i32,%dx.types.Handle,i32,i32,i32,i32,i32)
)"));
    auto& g = atomic->graph;
    auto add = g.stores.at(0).node, cas = g.stores.at(1).node, store = g.stores.at(2).node;
    auto old = g.operands(store)[3];
    auto args = g.operands(cas);
    check(g.outputs.empty() && g.events().size() == 3 && g[cas].kind == Kind::atomic &&
              g[cas].dxil == 79 && g[args[4]].bits == 5 && g[args[5]].bits == 9 &&
              g.stores[1].byte_offset(g, 0) == 40 && g[add].dxil == 78 &&
              g[old].kind == Kind::previous && g.operands(old)[0] == add &&
              g.slice(add).complete() && g.slice(cas).complete() && !g.slice(store).complete() &&
              reaches(g, old, cas) && atomic->issues.at(g[old].issue).cross_invocation,
          "Atomic previous value must not suppress or taint the update itself");

    auto read = trace(compute(R"(
 %loaded = call %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32 139,%dx.types.Handle %dst,i32 2,i32 0,i8 1,i32 4)
 %data = extractvalue %dx.types.ResRet.i32 %loaded,0
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 2,i32 4,i32 %data,i32 undef,i32 undef,i32 undef,i8 1,i32 4)
)",
                              R"(
%dx.types.ResRet.i32 = type { i32,i32,i32,i32,i32 }
declare %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32,%dx.types.Handle,i32,i32,i8,i32)
)"));
    auto& h = read->graph;
    auto load = h.reads.at(0).node;
    check(h.reads[0].byte_offset(h, 0) == 32 && h.stores[0].byte_offset(h, 0) == 36 &&
              h[h.operands(load).back()].kind == Kind::sources &&
              !h.slice(h.stores[0].node).complete(),
          "UAV state or distinct addresses lost");

    std::string shared = R"(
@mem = internal addrspace(3) global [64 x i32] undef, align 4
declare i32 @dx.op.flattenedThreadIdInGroup.i32(i32)
declare void @dx.op.barrier(i32,i32)
declare i32 @dx.op.waveReadLaneAt.i32(i32,i32,i32)
)";
    auto local = trace(compute(R"(
 %i = call i32 @dx.op.flattenedThreadIdInGroup.i32(i32 96)
 %ptr = getelementptr [64 x i32], ptr addrspace(3) @mem, i32 0, i32 %i
 store i32 %x, ptr addrspace(3) %ptr
 %v = load i32, ptr addrspace(3) %ptr
 %w = call i32 @dx.op.waveReadLaneAt.i32(i32 117,i32 %v,i32 3)
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 %i,i32 4,i32 %w,i32 undef,i32 undef,i32 undef,i8 1,i32 4)
)",
                               shared));
    auto& l = local->graph;
    auto w = l.operands(l.stores.at(0).node)[3], v = l.operands(w)[0];
    check(l[w].kind == Kind::wave && l[l.operands(w)[1]].bits == 3 &&
              l[v].kind == Kind::shared_load && l[l.operands(v)[1]].kind == Kind::shared_store &&
              l.slice(w).complete() && (l.slice(w).requirements.inputs & Requirements::wave) &&
              (l[w].requirements.conditions & Requirements::convergence),
          "Lost thread-local writer or active source lane requirement");

    // Distinct invocations can address the same element even when every
    // address is in range. A branch may also bypass the only local writer.
    auto ambiguous = [&](std::string writer) {
        auto program = trace(compute(R"(
 %i = call i32 @dx.op.flattenedThreadIdInGroup.i32(i32 96)
 %ptr = getelementptr [64 x i32], ptr addrspace(3) @mem, i32 0, i32 %i
)" + writer + R"(
 %v = load i32, ptr addrspace(3) %ptr
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 %i,i32 4,i32 %v,i32 undef,i32 undef,i32 undef,i8 1,i32 4)
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 %i,i32 8,i32 %x,i32 undef,i32 undef,i32 undef,i8 1,i32 4)
)",
                                     shared));
        auto& graph = program->graph;
        auto use = graph.stores.at(0).node;
        auto source = graph.operands(graph.operands(use)[3])[1];
        check(!graph.slice(use).complete() && graph[source].kind == Kind::sources &&
                  graph.slice(graph.stores.at(1).node).complete(),
              "Shared writer ambiguity lost or independent effect tainted");
    };
    ambiguous(R"(
 store i32 %x, ptr addrspace(3) %ptr
 %other = and i32 %i, 31
 %alias = getelementptr [64 x i32], ptr addrspace(3) @mem, i32 0, i32 %other
 store i32 1, ptr addrspace(3) %alias
)");
    ambiguous(R"(
 %go = icmp ult i32 %i, 32
 br i1 %go,label %write,label %read
write:
 store i32 %x, ptr addrspace(3) %ptr
 br label %read
read:
)");
    ambiguous(R"(
 store i32 %x, ptr addrspace(3) %ptr
 store i32 1, ptr addrspace(3) %ptr
)");

    auto allocation = [&](unsigned extra) {
        return analyse(compute("", "@mem = internal addrspace(3) global [8191 x i32] undef\n"
                                   "@tail = internal addrspace(3) global [" +
                                       std::to_string(extra) + " x float] undef\n"));
    };
    check(allocation(1) && !allocation(2), "Shared memory limit is in bytes across objects");

    auto mixed = trace(compute(R"(
 %ptr = getelementptr [64 x i32], ptr addrspace(3) @mem, i32 0, i32 0
 store i32 %x, ptr addrspace(3) %ptr
 call void @dx.op.barrier(i32 80,i32 8)
 %v = load i32, ptr addrspace(3) %ptr
 %a = atomicrmw add ptr addrspace(3) %ptr, i32 1 seq_cst
 %flag = icmp eq i32 %x, 0
 br i1 %flag,label %sync,label %end
sync:
 call void @dx.op.barrier(i32 80,i32 9)
 br label %end
end:
 call void @dx.op.rawBufferStore.i32(i32 140,%dx.types.Handle %dst,i32 %x,i32 4,i32 %v,i32 %a,i32 undef,i32 undef,i8 3,i32 4)
)",
                               shared));
    auto& m = mixed->graph;
    auto events = m.events();
    auto fence = NodeId(events.at(1).index), sync = NodeId(events.at(4).index);
    auto target = m.stores.at(0).node;
    auto operands = m.operands(target);
    auto object = m.operands(operands[3])[1];
    check(events.size() == 6 && m[object].bits == 64 && m.operands(object).size() == 4 &&
              m[operands[4]].kind == Kind::previous && m.operands(operands[4])[1] == object &&
              m[m.operands(operands[4])[0]].kind == Kind::shared_atomic &&
              m[fence].kind == Kind::barrier && !m[fence].requirements.conditions &&
              m[sync].kind == Kind::barrier && m.guard(sync) != m.guard(fence) &&
              reaches(m, m.guard(target), sync) && !reaches(m, m.guard(target), fence) &&
              (m.slice(target).requirements.conditions & Requirements::convergence) &&
              !m.slice(target).complete(),
          "Fence, rendezvous or interfering group writes lost");
    auto bad = trace(compute(" call void @dx.op.barrier(i32 80,i32 2)", shared));
    check(!bad->graph.slice(bad->graph.returned).complete(), "Unknown barrier disappeared");
}
void queries() {
    auto p = trace(shader(R"(
 %a = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 0,i32 4,i1 false)
 %s = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 3,i32 0,i32 3,i1 false)
 %m = call i32 @dx.op.sampleIndex.i32(i32 90)
 %size = call %dx.types.Dimensions @dx.op.getDimensions(i32 72,%dx.types.Handle %a,i32 %m)
 %w = extractvalue %dx.types.Dimensions %size,0
 %v = uitofp i32 %w to float
 %x = call %dx.types.ResRet.f32 @dx.op.textureGather.f32(i32 73,%dx.types.Handle %a,%dx.types.Handle %s,float %u,float %v,float undef,float undef,i32 0,i32 0,i32 2)
 %r = extractvalue %dx.types.ResRet.f32 %x, 1
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %r)
 ret void
)",
                          std::string(resources) + R"(
%dx.types.Dimensions = type {i32,i32,i32,i32}
declare i32 @dx.op.sampleIndex.i32(i32)
declare %dx.types.Dimensions @dx.op.getDimensions(i32,%dx.types.Handle,i32)
declare %dx.types.ResRet.f32 @dx.op.textureGather.f32(i32,%dx.types.Handle,%dx.types.Handle,float,float,float,float,i32,i32,i32)
)"));
    auto& g = p->graph;
    auto& sample = p->samples.at(0);
    auto args = g.operands(sample.node);
    auto dimensions = g.operands(g.operands(args[3])[0])[0];
    check(p->issues.empty() && sample.opcode == 73 && sample.texture == 0 && sample.sampler == 1 &&
              g[args[8]].bits == 2 && g[dimensions].dxil == 72 &&
              g[g.operands(dimensions)[1]].dxil == 90,
          "Gather channel or dimension dependencies");
}
void accesses() {
    auto p = trace(shader(R"(
 %a = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 0,i32 4,i1 false)
 %b = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 0,i32 5,i1 false)
 %s = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 3,i32 0,i32 3,i1 false)
 %t = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 3,i32 0,i32 4,i1 false)
 %c = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 2,i32 0,i32 3,i1 false)
 %x = call %dx.types.ResRet.f32 @dx.op.sample.f32(i32 60,%dx.types.Handle %a,%dx.types.Handle %s,float %u,float %u,float undef,float undef,i32 undef,i32 undef,i32 undef,float undef)
 %y = call %dx.types.ResRet.f32 @dx.op.sample.f32(i32 60,%dx.types.Handle %a,%dx.types.Handle %s,float %u,float %u,float undef,float undef,i32 undef,i32 undef,i32 undef,float undef)
 %alpha = extractvalue %dx.types.ResRet.f32 %x, 3
 %index = fptoui float %alpha to i32
 %cb = call %dx.types.CBufRet.f32 @dx.op.cbufferLoadLegacy.f32(i32 59,%dx.types.Handle %c,i32 %index)
 %v = extractvalue %dx.types.CBufRet.f32 %cb, 1
 %tex = select i1 %test, %dx.types.Handle %a, %dx.types.Handle %b
 br i1 %test, label %join, label %alt
alt:
 br label %join
join:
 %sampler = phi %dx.types.Handle [ %s,%entry ], [ %t,%alt ]
 %z = call %dx.types.ResRet.f32 @dx.op.sample.f32(i32 60,%dx.types.Handle %tex,%dx.types.Handle %sampler,float %u,float %v,float undef,float undef,i32 undef,i32 undef,i32 undef,float undef)
 %r = extractvalue %dx.types.ResRet.f32 %z, 2
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %r)
 ret void
)",
                          resources));
    auto& g = p->graph;
    auto x = p->samples.at(0).node, y = p->samples.at(1).node, z = p->samples.at(2).node;
    auto& cb = g.reads.at(0);
    check(p->issues.empty() && x != y && std::ranges::equal(g.operands(x), g.operands(y)) &&
              reaches(g, z, x) && !reaches(g, z, y) && reaches(g, out(g, 0).value, cb.node) &&
              !cb.byte_offset(g, 1) && cb.stride == 16 && cb.lane_stride == 4 &&
              reaches(g, cb.index, x),
          "Distinct occurrences, dynamic row or transitive sample lost");
    auto tex = g.operands(z)[0], sampler = g.operands(z)[1];
    check(g[tex].kind == Kind::select && g[sampler].kind == Kind::phi && !p->samples[2].texture &&
              !p->samples[2].sampler &&
              g.operands(tex)[0] == g.operands(g.operands(sampler)[0])[1] &&
              g.operands(tex)[2] == p->handles[1].node &&
              g.operands(sampler)[3] == p->handles[3].node,
          "Handle choices lost correlated paths");
    auto unsupported = trace(shader(R"(
 %a = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 0,i32 4,i1 false)
 %s = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 3,i32 0,i32 3,i1 false)
 %x = call %dx.types.ResRet.f32 @dx.op.sample.f32(i32 99,%dx.types.Handle %a,%dx.types.Handle %s,float %u,float %u,float undef,float undef,i32 undef,i32 undef,i32 undef,float undef)
 %pick = select i1 %test, %dx.types.Handle %a, %dx.types.Handle undef
 %y = call %dx.types.ResRet.f32 @dx.op.sample.f32(i32 60,%dx.types.Handle %pick,%dx.types.Handle %s,float %u,float %u,float undef,float undef,i32 undef,i32 undef,i32 undef,float undef)
 %r = extractvalue %dx.types.ResRet.f32 %x, 0
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %r)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %u)
 ret void
)",
                                    resources));
    auto& partial = unsupported->graph;
    check(unsupported->samples.at(0).opcode == 99 &&
              !partial.slice(out(partial, 0).value).complete() &&
              partial.slice(out(partial, 1).value).complete() &&
              reaches(partial, out(partial, 0).value, unsupported->samples[0].node),
          "Unsupported sample signature was lost or blocked independent outputs");
    auto& missing = unsupported->samples.at(1);
    check(!partial.slice(missing.node).complete() && missing.sampler == 1 && !missing.texture,
          "Undefined texture choice hid an independent sampler");
    auto buffers = trace(shader(R"(
 %c = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 2,i32 0,i32 3,i1 false)
 %r = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 1,i32 6,i1 false)
 %s = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 2,i32 7,i1 false)
 %a = call float @dx.op.cbufferLoad.f32(i32 58,%dx.types.Handle %c,i32 36,i32 4)
 %b = call %dx.types.ResRet.f32 @dx.op.rawBufferLoad.f32(i32 139,%dx.types.Handle %r,i32 48,i32 undef,i8 3,i32 4)
 %s2 = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 0,i32 2,i32 8,i1 false)
 %pick = select i1 %test, %dx.types.Handle %s, %dx.types.Handle %s2
 %d = call %dx.types.ResRet.f32 @dx.op.rawBufferLoad.f32(i32 139,%dx.types.Handle %pick,i32 3,i32 12,i8 15,i32 4)
 %invalid = select i1 %test, %dx.types.Handle %c, %dx.types.Handle %r
 %mixed = call float @dx.op.cbufferLoad.f32(i32 58,%dx.types.Handle %invalid,i32 36,i32 4)
 %enabled = extractvalue %dx.types.ResRet.f32 %b, 1
 %masked = extractvalue %dx.types.ResRet.f32 %b, 2
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 0,float %enabled)
 call void @dx.op.storeOutput.f32(i32 5,i32 0,i32 0,i8 1,float %masked)
 ret void
)",
                                resources));
    auto& h = buffers->graph;
    check(h.reads.at(0).byte_offset(h, 0) == 36 && h.reads[0].alignment == 4 &&
              h.reads.at(1).byte_offset(h, 1) == 52 && !h.reads[1].byte_offset(h, 2) &&
              h.reads.at(2).byte_offset(h, 2) == 116,
          "Byte, mask or stride addressing");
    check(h.slice(h.reads[2].node).complete() && !h.slice(h.reads.at(3).node).complete() &&
              !h.reads[3].byte_offset(h, 0),
          "Incompatible handle alternative accepted as a cbuffer");
    check(h.slice(out(h, 0).value).complete() && !h.slice(out(h, 1).value).complete(),
          "Masked lane contaminated the whole buffer access");
}

void packing() {
    auto p = trace(shader(R"(
 %cb = call %dx.types.Handle @dx.op.createHandle(i32 57,i8 2,i32 0,i32 3,i1 false)
 %wide = call %dx.types.CBufRet.f64 @dx.op.cbufferLoadLegacy.f64(i32 59,%dx.types.Handle %cb,i32 2)
 %narrow = call %dx.types.CBufRet.f16.8 @dx.op.cbufferLoadLegacy.f16(i32 59,%dx.types.Handle %cb,i32 1)
 ret void
)",
                          std::string(resources) + R"(
%dx.types.CBufRet.f16.8 = type {half,half,half,half,half,half,half,half}
%dx.types.CBufRet.f64 = type {double,double}
declare %dx.types.CBufRet.f16.8 @dx.op.cbufferLoadLegacy.f16(i32,%dx.types.Handle,i32)
declare %dx.types.CBufRet.f64 @dx.op.cbufferLoadLegacy.f64(i32,%dx.types.Handle,i32)
)"));
    auto& g = p->graph;
    auto& wide = g.reads.at(0);
    auto& narrow = g.reads.at(1);
    check(wide.byte_offset(g, 1) == 40 && !wide.byte_offset(g, 2) &&
              narrow.byte_offset(g, 3) == 22 && narrow.byte_offset(g, 7) == 30,
          "CBV lane width or packing");
}
} // namespace
void fixture::trace_tests() {
    branches();
    switches();
    selection();
    counted_loop();
    cycles();
    sequential_loops();
    nested_exits();
    effects();
    tables();
    snapshots();
    mutable_arrays();
    depth();
    vectors();
    numerical_flags();
    repeated_sample();
    texture_effects();
    queries();
    stage_effects();
    cross_invocation();
    accesses();
    packing();
}
