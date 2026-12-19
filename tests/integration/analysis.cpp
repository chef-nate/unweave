#include "cook.hpp"
#include <algorithm>
#include <iostream>
#include <numeric>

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
                pipelines += s.pipeline.has_value();
                ++slots;
            }
        }
    }
    for (auto& entry : result.entries) {
        auto& row = catalog.archives.at(entry.archive).shaders.at(entry.index);
        for (auto& state : entry.states) {
            check(catalog.pipelines.at(state.cache).states.at(state.state).stages.at(state.stage) ==
                      row.hash,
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
              p.groups == 913 && p.unique == 2818 && p.decoded == p.unique && p.complete == 17683 &&
              p.partial == 4496 && p.affected == 233 && p.discards == 1282 &&
              p.retained_bytes == p.graph_bytes && p.reflected == p.selected &&
              p.unchecked_stat == 0 && p.reused == 2150 &&
              one.analysis.entry_profiles.at("ps_6_6") + one.analysis.entry_profiles.at("vs_6_6") ==
                  p.selected,
          "Unexpected Ascent analysis");
    associations(one);
    request.workers = 8;
    auto eight = run(request);
    auto& a = one.analysis;
    auto& b = eight.analysis;
    check(!eight.error && a.maps == b.maps && a.profiles == b.profiles &&
              a.entry_profiles == b.entry_profiles && a.entries.size() == b.entries.size() &&
              a.programs.size() == b.programs.size(),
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
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
