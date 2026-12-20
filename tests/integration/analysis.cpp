#include "cook.hpp"
#include <algorithm>
#include <iostream>
#include <set>
#ifdef CHECK_DASHBOARD
#include <dashboard/dashboard.hpp>
#include <dashboard/live.hpp>
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>
#include <sstream>
#endif

using namespace unweave;
namespace {
void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
void associations(const Run& run) {
    auto& result = run.analysis;
    auto& catalog = *run.shaders;
    size_t slots = 0, states = 0, pipelines = 0;
    constexpr uint64_t local_factory = 0x9F41D10D68BB52D8ULL,
                       instanced_factory = 0x7E6253DCC60D6EBBULL;
    std::set<size_t> local, instanced;
    bool shared = false, different = false;
    for (auto& map : result.maps) {
        auto& owner = run.materials.at(map.owner).value();
        auto& resource = owner.resources.at(map.resource).value();
        auto& archive = catalog.archives.at(map.archive);
        auto& row = archive.maps.at(map.map);
        check(owner.identity.path == map.owner && resource.hash == row.hash &&
                  map.members.size() == row.count,
              "Declaring resource or map lost");
        for (size_t i = 0; i < row.count; ++i) {
            auto& member = map.members[i];
            auto& e = result.entries.at(member.entry);
            check(e.archive == map.archive && e.index == archive.indices.at(row.first + i),
                  "Reordered membership");
            for (auto& s : member.slots) {
                auto& md = resource.metadata.value();
                auto& group = s.mesh ? md.meshes.at(*s.mesh) : md.root;
                auto& slot =
                    (s.pipeline ? group.pipelines.at(*s.pipeline).stages : group.standalone)
                        .at(s.slot);
                check(slot.shader.value().resource == int(i) &&
                          uint32_t(slot.shader->frequency) == archive.shaders[e.index].frequency,
                      "Incorrect frozen slot");
                if (slot.shader->frequency == 0 && (group.vertex_factory == local_factory ||
                                                    group.vertex_factory == instanced_factory)) {
                    auto& program = result.programs.at(e.program.value());
                    check(!program.partial, "Incomplete local or instanced vertex shader");
                    auto& g = program.computation->graph;
                    if (std::ranges::any_of(g.blocks,
                                            [](auto& block) { return block.trip_count == 3; }))
                        (group.vertex_factory == local_factory ? local : instanced)
                            .insert(*e.program);
                }
                pipelines += s.pipeline.has_value();
                ++slots;
            }
        }
    }
    check(local.size() == 61 && instanced.size() == 61,
          "Missing fixed-trip vertex shader variants");
    for (auto index : local) {
        auto& program = *result.programs.at(index).computation;
        auto& g = program.graph;
        size_t positions = 0;
        for (auto& output : program.outputs) {
            if (output.name != "SV_Position")
                continue;
            for (unsigned lane = 0; lane < output.columns; ++lane) {
                auto* root = g.output({output.id, 0, lane});
                check(root && std::ranges::any_of(g.slice(root->value, false).nodes,
                                                  [&](auto id) {
                                                      return g[id].kind == shader::Kind::sample &&
                                                             g.blocks.at(g[id].block).trip_count ==
                                                                 3;
                                                  }),
                      "Vertex position lost the repeated noise sample");
                ++positions;
            }
        }
        check(positions == 4, "Missing vertex position");
    }
    for (auto& entry : result.entries) {
        auto& row = catalog.archives.at(entry.archive).shaders.at(entry.index);
        for (auto& state : entry.states) {
            auto& stages = catalog.pipelines.at(state.cache).states.at(state.state).stages;
            check(stages.at(state.stage) == row.hash && ((state.stage == 0 && row.frequency == 0) ||
                                                         (state.stage == 1 && row.frequency == 3)),
                  "Broken PSO association");
            ++states;
        }
        auto& first = result.entries.at(result.programs.at(entry.program.value()).first);
        check(entry.analysis && entry.wrapper && entry.analysis->reflection &&
                  entry.analysis->program == first.analysis->program,
              "Lost wrapper, reflection or sharing");
        if (&first != &entry) {
            shared = true;
            different |= entry.wrapper->tables != first.wrapper->tables ||
                         entry.wrapper->names != first.wrapper->names;
        }
    }
    std::cout << slots << " slots " << pipelines << " pipeline slots " << states
              << " PSOs, different wrappers " << different << "\n";
    check(slots == 74936 && pipelines == 3056 && states == 1204 && shared && different,
          "No linked slots or shared computations");
    for (auto& level : run.scene.levels)
        for (auto& mesh : level.meshes) {
            auto inherited = [&](const asset::ObjectLink& link) {
                if (!link.target || !link.target->path.ends_with(".M_SuperGrid_Metal"))
                    return false;
                auto& child = run.materials.at(link.target->path).value();
                if (!child.instance || !child.resources.empty() || !child.parent.target)
                    return false;
                auto it = std::ranges::find(result.maps, child.parent.target->path,
                                            &ShaderResults::Map::owner);
                if (it == result.maps.end() || it->members.empty())
                    return false;
                auto& entry = result.entries.at(it->members.front().entry);
                check(entry.analysis && !entry.analysis->program->graph.outputs.empty(),
                      "Missing parent graph");
                std::cout << child.identity.path << " inherits " << it->owner << "\n";
                return true;
            };
            if (std::ranges::any_of(mesh.overrides, inherited))
                return;
            if (mesh.mesh.target)
                for (auto& slot : run.geometry.at(mesh.mesh.target->path).value().materials)
                    if (inherited(slot.material))
                        return;
        }
    throw std::runtime_error("No inherited placement");
}
} // namespace
int main() try {
    auto inputs = cook_inputs();
    if (!inputs)
        return 77;
    Request request{.inputs = *inputs,
                    .world = world_path("/Game/Maps/Ascent/Ascent"),
                    .scope = ShaderScope::materials,
                    .retain = true};
    auto one = run(request);
    auto& p = one.progress.analysis;
    check(!one.error && p.memberships == 50913 && p.selected == 4972 && p.processed == p.selected &&
              p.groups == 913 && p.unique == 2818 && p.decoded == p.unique && p.complete == 22179 &&
              !p.partial && !p.affected && p.traces.bounds && p.traces.runtime &&
              p.discards == 1282 && !p.partial_discards && !p.unresolved_discard &&
              !p.entry_warnings && p.retained_bytes == p.graph_bytes && p.reflected == p.selected &&
              p.unchecked_stat == 0 && p.reused == 2150 &&
              one.analysis.profiles.at("ps_6_6").entries +
                      one.analysis.profiles.at("vs_6_6").entries ==
                  p.selected,
          "Unexpected Ascent analysis");
    associations(one);
#ifdef CHECK_DASHBOARD
    using dashboard::Page;
    auto report = dashboard::report(one.progress, request.world, &one);
    auto& stage = report[Page::shaders];
    check(stage.result == dashboard::Result::complete && stage.elapsed == p.elapsed &&
              report.shaders.done == int(p.decoded) && report.shaders.total == int(p.unique) &&
              stage.counts.at(5).second == "22179 / 0" && !report[Page::materials].available(),
          "Dashboard and runner disagree");
    dashboard::Dashboard app({std::move(report), {}});
    app.state.set_results(dashboard::results(one), dashboard::shader_results(one));
    app.state.show(Page::shaders);
    auto screen = ftxui::Screen::Create(ftxui::Dimension::Fixed(120), ftxui::Dimension::Fixed(40));
    ftxui::Render(screen, app.render({120, 40}));
    check(screen.ToString().contains("22179 / 0"), "Hidden trace totals");
    app.handle(ftxui::Event::Character("i"));
    auto& x = app.state.issues;
    check(app.state.browsing && x.shaders && size_t(x.count()) == p.selected,
          "Dashboard shader entry count");
    x.search = "5F8171CF97122638";
    x.refresh();
    app.state.sort_table(dashboard::Field::subject);
    std::ostringstream csv;
    x.write_csv(csv);
    check(x.count() > 0 && csv.str().contains("5F8171CF971226385FB3507BF4B2F5B868F30243") &&
              csv.str().contains("conditional"),
          "Missing landscape shader identity");
    app.state.show(Page::assets, true);
    check(x.extraction && x.search.empty(), "Shader filter leaked into assets");
    app.state.show(Page::shaders, true);
    check(x.shaders && !x.search.empty(), "Lost shader filter");
#endif
    request.workers = 8;
    auto eight = run(request);
    auto& a = one.analysis;
    auto& b = eight.analysis;
    check(!eight.error && a.maps == b.maps && a.profiles == b.profiles &&
              a.entries.size() == b.entries.size() && a.programs.size() == b.programs.size(),
          "Selection changed with workers");
    for (size_t i = 0; i < a.entries.size(); ++i) {
        auto& x = a.entries[i];
        auto& y = b.entries[i];
        check(x.archive == y.archive && x.index == y.index && x.program == y.program &&
                  x.states == y.states && x.container == y.container &&
                  x.wrapper->tables == y.wrapper->tables && x.wrapper->names == y.wrapper->names &&
                  x.analysis->program->graph == y.analysis->program->graph,
              "Worker-dependent graph or association");
    }
    request.retain = false;
    std::stop_source stop;
    auto cancelled = run(request, stop.get_token(), [&](auto& progress) {
        if (progress.analysis.processed)
            stop.request_stop();
    });
    auto& c = cancelled.progress.analysis;
    check(cancelled.progress.status == Status::cancelled && c.processed &&
              c.processed < c.selected && c.decoded && !c.retained_bytes &&
              std::ranges::none_of(
                  cancelled.analysis.entries, [](auto& e) { return e.analysis || e.wrapper; }),
          "Cancellation or summary retention");
    auto store = run({.inputs = *inputs,
                      .scope = ShaderScope::member,
                      .member = "1E6BF7B93DF10C2BC43B07E8F56ABE36354683F4"});
    auto& stats = store.progress.analysis;
    check(!store.error && stats.decoded == 1 && stats.no_outputs == 1 && !stats.partial &&
              !stats.discards && !stats.unresolved_discard && !stats.issues &&
              stats.traces.effects.stores == 1 && !stats.traces.effects.partial_stores,
          "Outputless UAV clear lost its write or acquired a discard");
    Request member{.inputs = *inputs,
                   .scope = ShaderScope::member,
                   .member = "04C33692951971815765574DAAE1EEBF7AD64F42",
                   .retain = true};
    auto retained = run(member);
    member.retain = false;
    auto summary = run(member);
    auto& effects = summary.progress.analysis.traces.effects;
    check(!retained.error && !summary.error &&
              effects == retained.progress.analysis.traces.effects && effects.atomics == 1 &&
              effects.sites() == 1 && effects.partial_atomics == 1 &&
              effects.cross_invocation == 1 && effects.incomplete && !effects.empty &&
              !summary.progress.analysis.unresolved_discard &&
              !summary.progress.analysis.retained_bytes &&
              retained.analysis.entries.at(0).analysis->program->graph.stores.size() == 1 &&
              summary.analysis.profiles.at("cs_6_6").effects == effects,
          "Atomic-only shader lost its observable effect or dependency gap");
#ifdef CHECK_DASHBOARD
    auto view = dashboard::shader_results(summary);
    view.search = "cross-invocation";
    view.refresh();
    std::ostringstream exported;
    view.write_csv(exported);
    check(view.count() == 1 && view.records.at(0).cause == "Partial" &&
              exported.str().contains("1 atomics") && exported.str().contains("Unresolved UAV"),
          "Compute gaps missing from filtered dashboard export");
    auto rows = dashboard::shader_results(store);
    check(rows.records.at(0).cause == "Complete", "Known write shown as a possible discard");
#endif
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
