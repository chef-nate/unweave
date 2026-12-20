#include "cook.hpp"
#include <algorithm>
#include <iostream>
#include <unweave/shader.hpp>

using namespace unweave;
using namespace unweave::shader;
namespace {
void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

Analysis control(asset::Session& session, const asset::ShaderCatalog& catalog,
                 std::string_view hash, Stage stage, size_t size = 0, bool cross = false) {
    for (auto& archive : catalog.archives) {
        if (!archive.path.contains("SM6"))
            continue;
        auto entry = std::ranges::find(archive.shaders, hash, &asset::ShaderEntry::hash);
        if (entry == archive.shaders.end())
            continue;
        auto group = session.read_group(archive, entry->group);
        if (!group)
            throw std::runtime_error(group.error().message);
        auto member = group->member(archive, entry - archive.shaders.begin());
        auto wrapper = asset::read_wrapper(member).value();
        auto bytes = member.subspan(wrapper.code_offset, wrapper.code_size);
        std::vector<uint8_t> original(bytes.begin(), bytes.end());
        auto result = analyse(bytes, {stage, Version{6, 6}});
        if (!result)
            throw std::runtime_error(std::string(hash) + ": " + result.error().message);
        check(std::ranges::equal(bytes, original), "Shader bytes changed");
        check(result->bitcode.offset + wrapper.code_offset == wrapper.dxil_offset &&
                  (!size || result->bitcode.size == size) &&
                  result->bitcode.size == wrapper.dxil_size && result->psv &&
                  result->program->legacy_override && result->program->layout.contains("i8:32") &&
                  result->program->dxil == Version{1, 6},
              "Wrong DXIL range or import profile");
        for (auto& d : result->diagnostics)
            std::cerr << d << "\n";
        check(result->reflection.has_value() && result->diagnostics.empty(), "Expected clean STAT");
        auto& p = *result->program;
        check(!p.entry.empty() && p.issues.empty() != cross &&
                  std::ranges::all_of(p.issues, &Issue::cross_invocation),
              "Unexpected control dependency status");
        if (size)
            check(p.entry == "Main" && p.validator &&
                      std::ranges::all_of(
                          p.resources, [](auto& r) { return r.name.empty() && !r.type.empty(); }),
                  "Expected stripped executable names and typed resources");
        return std::move(*result);
    }
    throw std::runtime_error("Missing SM6 control");
}
// Start at the material multiplier and inspect consumers before lighting.
bool wall_roughness(const Analysis& ps) {
    const auto& p = *ps.program;
    auto named = [&](NodeId handle, std::string_view name) {
        auto resource = p.handles.at(p.graph[handle].index).resource;
        return std::ranges::any_of(ps.reflection->names, [&](auto& entry) {
            return entry.resource == resource && entry.name == name;
        });
    };
    const auto& g = p.graph;
    auto uses = g.uses();
    for (auto& read : g.reads) {
        if (read.address != Read::Address::legacy_row || read.byte_offset(g, 3) != 156 ||
            !named(g.operands(read.node).front(), "UniformBufferConstants_Material"))
            continue;
        for (auto use : uses.at(uint32_t(read.node))) {
            auto lane = use.user;
            if (g[lane].kind != Kind::projection || g[lane].index != 3)
                continue;
            for (auto [id, operand] : uses.at(uint32_t(lane))) {
                if (g[id].kind != Kind::instruction ||
                    g.instructions.at(g[id].index).opcode != "fmul")
                    continue;
                auto green = g.operands(id)[1 - operand];
                if (g[green].kind != Kind::projection || g[green].index != 1 ||
                    g[g.operands(green).front()].kind != Kind::sample)
                    continue;
                auto sample = g.operands(green).front();
                if (named(g.operands(sample).front(), "Material_Texture2D_2") &&
                    std::ranges::any_of(uses.at(uint32_t(id)),
                                        [&](Use u) { return g[u.user].dxil == 7; }))
                    return true;
            }
        }
    }
    return false;
}
void computations(const Program& p) {
    auto& g = p.graph;
    check(g.discards.size() == 1 && g.reads.size() == 33, "SmRocks event inventory");
    auto sample = [&](unsigned reg) {
        for (auto& s : p.samples)
            if (p.handles.at(s.texture.value()).index == reg)
                return s.node;
        throw std::runtime_error("Missing sampled register");
    };
    auto a = sample(4), b = sample(5), cube = sample(7);
    auto args = [&](NodeId id) { return g.operands(id); };
    auto instruction = [&](NodeId id, std::string_view name, std::string_view predicate = "") {
        auto& n = g[id];
        return n.kind == Kind::instruction && g.instructions.at(n.index).opcode == name &&
               g.instructions.at(n.index).predicate == predicate;
    };
    auto uses = [&](NodeId root, NodeId target) {
        return std::ranges::contains(g.slice(root, false).nodes, target);
    };
    auto lane = [&](NodeId root, NodeId event, unsigned index) {
        return std::ranges::any_of(g.slice(root, false).nodes, [&](auto id) {
            return g[id].kind == Kind::projection && g[id].index == index && args(id)[0] == event;
        });
    };
    auto material = [&](NodeId id, unsigned byte) {
        if (g[id].kind != Kind::projection)
            return false;
        auto read = args(id)[0];
        if (g[read].kind != Kind::read)
            return false;
        auto& handle = p.handles.at(g[args(read)[0]].index);
        return handle.index == 3 && g.reads.at(g[read].index).byte_offset(g, g[id].index) == byte;
    };
    check(args(a)[2] == args(b)[2] && args(a)[3] == args(b)[3] && args(a)[9] != args(b)[9],
          "Expected shared UVs and distinct bias");
    for (unsigned col : {0, 1}) {
        auto coord = args(a)[2 + col];
        check(g[coord].kind == Kind::input && g[coord].index == 4 && g[args(coord)[2]].bits == col,
              "Unexpected Diffuse A coordinate source");
    }
    check(g[cube].dxil == 62 && lane(cube, a, 3) && !lane(cube, b, 3),
          "Cube coordinates lost the transitive alpha dependency");
    // A + (B-A)*saturate(x <= 0 ? 0 : exp2(log2(x)*p)).
    auto zero = [&](NodeId id) { return g[id].kind == Kind::constant && g[id].bits == 0; };
    NodeId shared_weight = NodeId::none;
    for (unsigned col : {0, 1, 2}) {
        auto* channel = g.output({0, 0, col});
        check(channel && uses(channel->value, cube), "Cube does not reach target");
        bool blend = false;
        for (auto id : g.slice(channel->value, false).nodes) {
            if (!instruction(id, "fadd"))
                continue;
            auto product = args(id)[0], base = args(id)[1];
            if (!instruction(product, "fmul") || !lane(base, a, col))
                continue;
            auto diff = args(product)[0], weight = args(product)[1];
            if (!instruction(diff, "fsub") || args(diff)[1] != base ||
                !lane(args(diff)[0], b, col) || g[weight].dxil != 7)
                continue;
            auto choice = args(weight)[0];
            if (g[choice].kind != Kind::select || !instruction(args(choice)[0], "fcmp", "ole") ||
                !zero(args(args(choice)[0])[1]) || !zero(args(choice)[1]) ||
                g[args(choice)[2]].dxil != 21)
                continue;
            auto exponent = args(args(choice)[2])[0];
            if (!instruction(exponent, "fmul") || !material(args(exponent)[1], 116))
                continue;
            auto log = args(exponent)[0];
            if (g[log].dxil != 23)
                continue;
            auto x = args(log)[0];
            if (x != args(args(choice)[0])[0] || !lane(x, a, 3) || lane(x, b, 3))
                continue;
            blend = std::ranges::any_of(g.slice(x, false).nodes,
                                        [&](auto child) { return material(child, 112); });
            if (blend) {
                check(!col || weight == shared_weight, "RGB channels lost their shared weight");
                shared_weight = weight;
                break;
            }
        }
        check(blend, "Missing guarded Diffuse A alpha blend");
    }
    auto& d = g.discards.front();
    check(instruction(d.predicate, "fcmp", "olt") && uses(d.effective, d.predicate) &&
              uses(d.effective, d.guard),
          "Explicit discard comparison");
    auto controls = args(d.guard);
    check(controls.size() == 1 && g[controls[0]].kind == Kind::edge &&
              g.edges.at(g[controls[0]].index).test == Edge::Test::when_true,
          "Discard branch");
    auto test = args(controls[0])[1];
    check(instruction(test, "fcmp", "ogt") && g[args(test)[0]].dxil == 6 &&
              !uses(d.predicate, test) && uses(g.discarded, test),
          "Missing controlling abs comparison");
    auto color = args(args(test)[0])[0];
    auto input = std::ranges::find(p.inputs, g[color].index, &SignatureElement::id);
    check(g[color].kind == Kind::input && input != p.inputs.end() && input->name == "COLOR" &&
              input->indices.at(0) == 1 && g[args(color)[2]].bits == 2,
          "Expected COLOR1.z");
    auto* target_alpha = g.output({0, 0, 3});
    check(target_alpha, "Missing alpha");
    auto& alpha = *target_alpha;
    check(g[alpha.value].kind == Kind::constant && !g[alpha.value].bits &&
              !uses(alpha.written, d.effective) && uses(alpha.visible, d.effective),
          "Raw alpha, write and discard coverage must stay separate");
}
void bindings(const Analysis& result) {
    auto& p = *result.program;
    auto& reflection = *result.reflection;
    auto bound = [&](size_t handle, ResourceClass category, uint32_t reg, std::string name) {
        auto& h = p.handles.at(handle);
        auto& b = p.resources.at(h.resource.value()).binding;
        auto label = std::ranges::find(reflection.names, *h.resource, &Reflection::Name::resource);
        return h.source && h.properties && h.index == reg && h.array_offset == 0 &&
               b.category == category && b.space == 0 && b.lower == reg &&
               label != reflection.names.end() && label->name == name;
    };
    check(std::ranges::count(p.samples, 61, &Sample::opcode) == 5,
          "Expected five SampleBias sites");
    for (uint32_t t : {4, 5}) {
        auto name = "Material_Texture2D_" + std::to_string(t - 2);
        check(std::ranges::any_of(p.samples,
                                  [&](auto& s) {
                                      return s.opcode == 61 &&
                                             bound(s.texture.value(), ResourceClass::srv, t,
                                                   name) &&
                                             bound(s.sampler.value(), ResourceClass::sampler, t - 1,
                                                   name + "Sampler");
                                  }),
              "SmRocks SampleBias texture or sampler mismatch");
    }
    auto material = std::ranges::find(reflection.types, "UniformBufferConstants_Material",
                                      &TypeAnnotation::type);
    check(material != reflection.types.end() && material->bytes == 364 &&
              material->fields.at(0).name == "Material_PreshaderBuffer" &&
              material->fields.at(0).offset == 0 &&
              material->fields.at(0).type == "[17 x <4 x float>]",
          "Missing SmRocks buffer layout");
}
void stages(asset::Session& session, const asset::ShaderCatalog& catalog) {
    struct Case {
        const char* hash;
        unsigned limit, emits, cuts;
        bool repeated;
    };
    for (auto c : {Case{"2BB7AD1BD541499FB68FDC5CE8406BA0B8F8F5B8", 3, 3, 0, false},
                   Case{"43FF4602CCFF50556E0049DBE82D565FAEBFF5E9", 18, 18, 6, false},
                   Case{"1D19C22270370237804ED763217667E2928D3266", 24, 3, 1, true},
                   Case{"86639B9E52E74F131A415C26A52F0D9507C873B4", 24, 3, 1, true}}) {
        auto a = control(session, catalog, c.hash, Stage::geometry);
        auto& g = a.program->graph;
        auto gs = a.program->geometry.value();
        check(gs.max_vertices == c.limit && gs.instances == 1 && gs.streams == 1 &&
                  gs.primitive == 3 && gs.topology == 5 && g.outputs.empty() &&
                  g.streams.size() == c.emits + c.cuts,
              "Geometry properties");
        unsigned emits = 0, vertices = 0;
        for (auto& e : g.streams) {
            auto s = g.slice(e.node);
            check(s.complete() && !e.stream, "Partial geometry stream");
            if (g[e.node].kind == Kind::cut)
                continue;
            ++emits;
            check(e.components.size() == (c.limit == 3    ? 7
                                          : c.limit == 18 ? 8
                                                          : 13) &&
                      (g.blocks[g[e.node].block].loop != UINT32_MAX) == c.repeated &&
                      !(s.requirements.conditions & Requirements::unwritten),
                  "Missing per-visit geometry snapshot");
            for (auto id : s.nodes)
                if (g[id].kind == Kind::input)
                    vertices |= 1u << g[g.operands(id)[3]].bits;
        }
        check(emits == c.emits && vertices == 7, "Missing emitted vertex dependencies");
    }
    for (auto hash :
         {"003B23B98C6B0CEAEF94001DDD7CBBF864EB042B", "00AB59138BE8B059A817B4AFA2A3A5A3681D4CD2",
          "07487D6BB766F4E1C68827E3A9766706E7D6CBEC", "4323804EDAAF7E2A7582678920A009813E2EFB46"}) {
        auto a = control(session, catalog, hash, Stage::compute);
        auto& g = a.program->graph;
        check(a.program->compute && !g.stores.empty() &&
                  std::ranges::all_of(g.stores,
                                      [&](auto& r) {
                                          return g.slice(r.node).complete() &&
                                                 r.address != Access::Address::unresolved;
                                      }),
              "Missing compute destinations");
    }
    struct ComputeCase {
        const char* hash;
        size_t writes, partial;
    };
    for (auto c : {ComputeCase{"15998A74AE27E60FB65DAE34E3667F44846483B4", 3, 0},
                   ComputeCase{"09A527DF587D00C59824C99F7CC6528490FFC96E", 4, 0},
                   ComputeCase{"4C392669326826F3926C09D74EDCB87250CCF9A2", 5, 0},
                   ComputeCase{"7F36020B7C49EC295B1179EF9E284EC7FF96346F", 2, 1},
                   ComputeCase{"4C53A11123BF3963D0008E948418E904F9F5FBAF", 5, 1},
                   ComputeCase{"0A96919E4CED961D62105BBA5E0F2062A97FC875", 2, 1},
                   ComputeCase{"A80633A288AE078CC432146D03CD64A0782E4A2D", 8, 3},
                   ComputeCase{"9679F17106A3CF24C8FBC8BB2FBAB9756E2DCF90", 2, 2}}) {
        auto a = control(session, catalog, c.hash, Stage::compute, 0, c.partial != 0);
        auto& g = a.program->graph;
        size_t partial = 0;
        bool wave = false;
        for (auto& r : g.stores) {
            auto s = g.slice(r.node);
            partial += !s.complete();
            wave |= bool(s.requirements.inputs & Requirements::wave);
            if (!s.complete())
                check(std::ranges::any_of(s.nodes,
                                          [&](auto i) { return g[i].kind == Kind::sources; }),
                      "Missing possible writers");
        }
        if (std::string_view(c.hash).starts_with("09A527DF") ||
            std::string_view(c.hash).starts_with("4C392669")) {
            size_t local = 0;
            for (const auto& event : g.events()) {
                check(event.type != Event::Type::barrier, "Unexpected group barrier");
                if (event.type != Event::Type::shared_load)
                    continue;
                auto id = NodeId(event.index);
                auto source = g.operands(id)[1];
                check(g[source].kind == Kind::shared_store && g[source].index == g[id].index &&
                          g.slice(id).complete(),
                      "Unfenced load lost its unique writer");
                ++local;
            }
            check(local == 3, "Unexpected number of private shared loads");
        }
        check(c.partial || wave, "Missing wave participation");
        check(g.stores.size() == c.writes && partial == c.partial,
              "Cross-invocation gaps escaped their slices");
    }
}
void complex_loops(asset::Session& session, const asset::ShaderCatalog& catalog) {
    enum Case { runtime, exact, early, voxel };
    for (auto [hash, kind] : {std::pair{"03DC12B0A2814285F10A184BF7A7EF33017D6909", runtime},
                              {"0595562F83B4EF0380DC4A07E32DB14F096D1220", exact},
                              {"15A1877FE02E7A44A14A3958E1369F41EE1516BF", early},
                              {"E83E9637500AE6628F776C6BFD7403D6E27AAD1B", voxel}}) {
        auto a = control(session, catalog, hash, Stage::pixel);
        auto& p = *a.program;
        auto& g = p.graph;
        auto& outer = g.loops.at(0);
        auto exits = [&](unsigned loop, const Slice& slice) {
            return std::ranges::count_if(g.edges, [&](auto& e) {
                return g.in_loop(e.from, loop) && !g.in_loop(e.to, loop) &&
                       std::ranges::contains(slice.nodes, e.guard);
            });
        };
        auto normal = g.slice(g.returned);
        check(normal.complete() && outer.parent == UINT32_MAX, "Lost normal return");
        if (kind == early) {
            check(outer.exiting == UINT32_MAX && exits(0, normal) == 2 &&
                      !g.blocks[outer.header].trip_count,
                  "Early exit became a fixed count");
            continue;
        }
        auto& inner = g.loops.at(1);
        check(inner.parent == 0 && g.in_loop(inner.latch, 0), "Missing inner loop");
        if (kind == exact)
            check(g.blocks[outer.header].trip_count && g.blocks[inner.header].trip_count,
                  "Missing nested visit counts");
        if (kind == runtime) {
            auto target = g.slice(g.outputs.at(0));
            check(std::ranges::any_of(p.samples,
                                      [&](auto& s) {
                                          return s.opcode == 60 && g.in_loop(g[s.node].block, 1) &&
                                                 std::ranges::contains(target.nodes, s.node);
                                      }),
                  "Missing inner implicit-LOD sample");
        }
        if (kind == voxel) {
            auto& d = g.discards.at(0);
            auto guard = g.slice(d.guard);
            check(g[d.predicate].kind == Kind::constant && g[d.predicate].bits == 1 &&
                      g.slice(g.discarded).complete() && guard.complete() && g.loops.size() == 3 &&
                      g.loops[2].parent == 0,
                  "Voxel traversal or constant-true kill missing");
            for (unsigned i : {0, 1, 2})
                check(exits(i, guard) >= 2, "Voxel guard lost a traversal exit");
            check(std::ranges::any_of(
                      guard.nodes,
                      [&](auto id) {
                          if (g[id].kind != Kind::read || !g.in_loop(g[id].block, 0))
                              return false;
                          auto handle = g.operands(id)[0];
                          auto resource = p.handles.at(g[handle].index).resource;
                          return std::ranges::any_of(a.reflection->names, [&](auto& n) {
                              return n.resource == resource && n.name.contains("BlockBuffer");
                          });
                      }),
                  "Voxel kill no longer depends on block data");
        }
    }
}
void recurrences(asset::Session& session, const asset::ShaderCatalog& catalog) {
    // One component can depend on loop exit without reading the mutable object.
    for (auto stage : {Stage::pixel, Stage::vertex}) {
        bool msaa = stage == Stage::pixel;
        auto a = control(session, catalog,
                         msaa ? "23B6CBE8A19BD88A30A6776DF51938A24952AA19"
                              : "B22A410D19CE14E951649CCD9A63B3BF22F6532E",
                         stage);
        auto& g = a.program->graph;
        auto* independent = g.output(msaa ? Component{0, 0, 3} : Component{2, 0, 0});
        auto* dependent = g.output({0, 0, 0});
        check(independent && dependent && g.slice(*independent).complete() &&
                  g.slice(*dependent).complete() && !g.loops.empty() &&
                  std::ranges::contains(g.slice(independent->written).nodes, g.returned),
              "Missing normal return through mutable loop");
        auto uses_store = [&](const Output& o) {
            return std::ranges::any_of(g.slice(o).nodes,
                                       [&](auto id) { return g[id].kind == Kind::definition; });
        };
        check(uses_store(*dependent) && !uses_store(*independent),
              "Private state leaked between outputs");
        auto header = g.loops.front().header;
        check(g.blocks[header].trip_count == 4, "Unexpected table loop visits");
        if (msaa) {
            size_t reads = 0;
            for (auto id : g.slice(*dependent).nodes) {
                if (g[id].kind != Kind::lookup)
                    continue;
                auto lanes = g.operands(g.operands(id)[0]);
                check(lanes.size() == 5, "Missing MSAA lanes");
                for (unsigned k = 0; k < lanes.size(); ++k) {
                    auto& def = g[lanes[k]];
                    check(def.kind == Kind::definition && def.block == header && def.lane == k &&
                              def.index == g[id].index,
                          "Stale MSAA table definition");
                }
                ++reads;
            }
            check(reads > 0, "Missing MSAA table read");
        } else {
            unsigned mask = 0;
            for (auto& e : g.events()) {
                if (e.type != Event::Type::lookup || g.blocks[e.block].loop != UINT32_MAX)
                    continue;
                auto id = NodeId(e.index);
                if (g[NodeId(g[id].index)].index != UINT32_MAX)
                    continue;
                auto update = g.operands(id)[0];
                check(g[update].kind == Kind::update, "Expected neighbour update");
                auto def = g.operands(update)[0], carry = g.operands(update)[1];
                auto index = g.operands(def)[1];
                auto step = g.operands(index)[3];
                check(g[update].lane == g[id].lane && g[update].lane < 4 &&
                          g[def].block == header && g[carry].kind == Kind::phi &&
                          g.operands(carry)[3] == update && g[index].kind == Kind::phi &&
                          g[g.operands(index)[1]].bits == 0 &&
                          g.instructions.at(g[step].index).opcode == "add" &&
                          g.operands(step)[0] == index && g[g.operands(step)[1]].bits == 1,
                      "Landscape update must reach all four neighbours in order");
                mask |= 1u << g[id].lane;
            }
            check(mask == 15, "Lost landscape neighbour");
        }
    }
    for (auto hash :
         {"9094D09F72FB06D9A075EB8DCB29AAB50D03294D", "CCCC7B9E6D7BDEACB277DE51882F6599ED4F2C48",
          "959B4F5627676328CDFA29893FF2211468F858DC"}) {
        auto a = control(session, catalog, hash, Stage::pixel);
        auto& g = a.program->graph;
        check(std::ranges::any_of(g.outputs,
                                  [&](auto& o) {
                                      return std::ranges::any_of(g.slice(o).nodes, [&](auto id) {
                                          return g[id].kind == Kind::definition &&
                                                 g.blocks[g[id].block].loop != UINT32_MAX;
                                      });
                                  }),
              "Missing per-visit pixel definitions");
    }
    auto late = control(session, catalog, "089A6038635969C5EEC513A04E9A6EEC7E5E1D8D", Stage::pixel);
    auto& table = late.program->graph;
    check(table.loops.empty() && std::ranges::any_of(table.definitions,
                                                     [&](Site site) {
                                                         return site != UINT32_MAX &&
                                                                site >= table.blocks.at(1).first;
                                                     }),
          "Lost late table initialization");
    for (auto [hash, arrays] : {std::pair{"00009DD97201AF5B84BD3FC7BDEB5BA91075FA0D", 13u},
                                {"002F9BC4A7B4D50BD6096C088A4B694432D683D2", 9u}}) {
        auto cloth = control(session, catalog, hash, Stage::vertex);
        auto& p = *cloth.program;
        auto& g = p.graph;
        auto pos = std::ranges::find(p.outputs, "SV_Position", &SignatureElement::name);
        auto five = [](auto& n) { return n.kind == Kind::table && n.count == 5; };
        check(pos != p.outputs.end() && std::ranges::count_if(g.nodes, five) == arrays,
              "Missing cloth arrays");
        auto* x = g.output({pos->id, 0, 0});
        check(x && g.slice(*x).complete(), "Missing cloth position");
        auto position = g.slice(*x);
        check((position.requirements.conditions & Requirements::bounds) &&
                  (position.requirements.inputs & Requirements::resource),
              "Unconditional cloth position");
        size_t reads = 0;
        for (auto id : position.nodes) {
            auto& n = g[id];
            if (n.kind != Kind::lookup || g[NodeId(n.index)].count != 5)
                continue;
            auto args = g.operands(id);
            check(args.size() == 2, "Expected dynamic cloth subscript");
            auto index = args[1];
            check(g[args[0]].count == 5 && g[index].kind == Kind::instruction &&
                      g.instructions.at(g[index].index).opcode == "add" &&
                      g[g.operands(index)[0]].kind == Kind::phi &&
                      g[g.operands(index)[1]].bits == 1 && g.blocks.at(n.block).loop != UINT32_MAX,
                  "Cloth lost incremented subscript");
            ++reads;
        }
        check(reads > 0, "No indexed influences in position");
    }
    enum Case { atmosphere, msaa, bones, material };
    for (auto [hash, kind] : {std::pair{"004E05EC1901A8F8415370BBD4314232253BCE7A", atmosphere},
                              {"5DC57F47116864026D0E6DE962DA860F27A23B84", msaa},
                              {"66BE905B17CF2BC9A731A662F28CE9B34A8A2891", bones},
                              {"0298CED326E7B13B3266C915414B6374672BA76F", material}}) {
        auto a = control(session, catalog, hash,
                         kind == bones || kind == material ? Stage::vertex : Stage::pixel);
        auto& g = a.program->graph;
        check(!g.loops.empty() && g.slice(g.returned).complete(), "Missing recovered loop");
        auto& loop = g.loops.front();
        auto test = std::ranges::find(g.edges, loop.exiting, &Edge::from);
        check(test != g.edges.end() && g.operands(test->guard).size() > 1, "Missing loop exit");
        auto condition = g.operands(test->guard)[1];
        auto in_loop = [&](const Node& n) {
            return n.block != UINT32_MAX && g.blocks[n.block].loop != UINT32_MAX;
        };
        if (kind == atmosphere) {
            check(g[condition].kind == Kind::instruction &&
                      g.instructions.at(g[condition].index).opcode == "fcmp" &&
                      (g.slice(g.returned).requirements.conditions & Requirements::termination) &&
                      std::ranges::any_of(a.program->samples,
                                          [&](auto& s) {
                                              return in_loop(g[s.node]) && s.opcode == 62 &&
                                                     g[g.operands(s.node)[2]].kind != Kind::unused;
                                          }),
                  "Lost atmosphere sampling or floating termination");
        } else if (kind == msaa)
            check(std::ranges::any_of(g.nodes, [&](auto& n) { return n.dxil == 75 && in_loop(n); }),
                  "Missing repeated MSAA position");
        else if (kind == bones)
            check(loop.max_visits == 255 && !g.blocks[loop.header].trip_count &&
                      (g.slice(condition).requirements.inputs & Requirements::resource),
                  "Bone influence maximum became a fixed count");
        else
            check(std::ranges::any_of(g.nodes, [&](auto& n) { return n.dxil == 13 && in_loop(n); }),
                  "Missing material recurrence");
    }
}
} // namespace

int main() try {
    auto inputs = cook_inputs();
    if (!inputs)
        return 77;
    auto session = asset::Session::open(*inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    auto catalog = (*session)->shader_catalog().value();
    recurrences(**session, *catalog);
    complex_loops(**session, *catalog);
    stages(**session, *catalog);
    auto vs = control(**session, *catalog, "2353E9A0D9B4BA9C497F3E98DB28AF998983AE11",
                      Stage::vertex, 5980);
    auto ps = control(**session, *catalog, "FDF9BECEB83DE98A70B0BC685F41ED55F143630A", Stage::pixel,
                      6704);
    auto rocks = control(**session, *catalog, "1615ACEF7A76E5A6E8A9C903DFBF26FA84FC4C0D",
                         Stage::pixel, 7612);
    auto integrated = run({.inputs = *inputs,
                           .workers = 8,
                           .member = "1615ACEF7A76E5A6E8A9C903DFBF26FA84FC4C0D",
                           .retain = true});
    check(!integrated.error && integrated.materials.empty() &&
              integrated.progress.analysis.unique == 1 &&
              integrated.analysis.entries.at(0).analysis &&
              integrated.analysis.entries.at(0).analysis->program->graph == rocks.program->graph,
          "Standalone and extracted graphs disagree");
    auto uv = [](auto& row) { return row.name == "TEXCOORD" && row.index == 4 && row.reg == 4; };
    auto input = std::ranges::find_if(ps.inputs, uv);
    check(std::ranges::any_of(vs.outputs, uv) && input != ps.inputs.end() &&
              input->exclusive_mask == 3 && input->element &&
              std::ranges::any_of(ps.program->inputs,
                                  [&](auto& e) {
                                      return e.id == *input->element && e.usage == 3 &&
                                             e.interpolation && e.component == 9;
                                  }) &&
              std::ranges::any_of(ps.inputs,
                                  [](auto& e) {
                                      return e.name == "SV_IsFrontFace" && e.system_value == 9 &&
                                             e.element;
                                  }),
          "Missing TEXCOORD4.xy");
    check(vs.program->samples.empty() && ps.program->samples.size() == 7 &&
              rocks.program->samples.size() == 9,
          "Wrong sample inventory");
    auto fast = [](const Analysis& a) {
        return std::ranges::count_if(a.program->precision, [](auto& f) {
            return f.reassociate && f.no_nan && f.no_inf && f.no_signed_zero && f.reciprocal &&
                   f.contract && f.approximate;
        });
    };
    check(fast(vs) == 77 && fast(ps) == 203 && fast(rocks) == 245,
          "Unexpected fast math flags after import");
    check(std::ranges::any_of(
              vs.reflection->names,
              [](auto& row) { return row.name == "LocalVF_VertexFetch_TexCoordBuffer"; }),
          "Missing LocalVF reflection");
    auto& vertex = vs.program->graph;
    check(std::ranges::count(vertex.reads, Read::Address::typed_element, &Read::address) == 5 &&
              std::ranges::all_of(vertex.reads,
                                  [&](auto& read) {
                                      return read.address != Read::Address::typed_element ||
                                             (!read.byte_offset(vertex, 0) &&
                                              vertex[read.index].kind != Kind::constant);
                                  }),
          "Vertex fetch indices or invented typed stride");
    check(wall_roughness(ps), "Missing saturated green times row 9.w");
    bindings(rocks);
    computations(*rocks.program);
    for (auto* p : {vs.program.get(), ps.program.get(), rocks.program.get()}) {
        auto& g = p->graph;
        check(g.outputs.size() == (p->stage == Stage::vertex ? 35 : 4),
              "Unexpected output components");
        for (auto& out : g.outputs)
            check(g.slice(out.value).complete() && g.slice(out.visible).complete(),
                  "Partial output trace");
        std::cout << g.nodes.size() << " nodes, " << g.children.size() << " operands, "
                  << g.reads.size() << " reads\n";
    }
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
