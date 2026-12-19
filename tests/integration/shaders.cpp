#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <unweave/run.hpp>
using namespace unweave::asset;
namespace {
void check(bool ok, const std::string& message) {
    if (!ok)
        throw std::runtime_error(message);
}
uint32_t sort_key(const std::string& hash) {
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i)
        v |= uint32_t(std::stoul(hash.substr(2 * i, 2), nullptr, 16)) << (8 * i);
    return v;
}
void membership(const MaterialResource& resource, const ShaderArchive& a, const ShaderMap& m,
                int ordinal) {
    check(m.count == 19, "Unexpected SM6 member count");
    auto& metadata = resource.metadata.value();
    size_t count = 0;
    auto verify = [&](const FrozenMap& group) {
        auto row = [&](const FrozenSlot& slot) {
            if (!slot.shader)
                return;
            auto& s = *slot.shader;
            check(s.resource >= 0 && uint32_t(s.resource) < m.count,
                  "Invalid frozen resource ordinal");
            auto& e = a.shaders.at(a.indices.at(m.first + s.resource));
            check(e.frequency == uint32_t(s.frequency) && sort_key(e.hash) == s.sort_key,
                  "Frozen identity mismatch");
            if (!count)
                check(group.vertex_factory == 0x391C2B78C893A52AULL &&
                          s.type == 0x0437E0BB996F1E5CULL && s.frequency == 3 &&
                          s.resource == ordinal && slot.permutation == 0,
                      "First StoneBrickWall row");
            ++count;
        };
        for (auto& s : group.standalone)
            row(s);
        for (auto& p : group.pipelines)
            for (auto& s : p.stages)
                row(s);
    };
    verify(metadata.root);
    for (auto& g : metadata.meshes)
        verify(g);
    check(count == 30, "Unexpected frozen row count");
}
} // namespace
int main(int argc, char** argv) try {
    auto r = unweave::arguments(argc, argv);
    if (!r)
        return 77;
    auto s = Session::open(r->inputs);
    if (!s)
        throw std::runtime_error(s.error().message);
    std::stop_source stopped;
    stopped.request_stop();
    check(!(*s)->shader_catalog(stopped.get_token()), "Ignored cancellation");
    auto result = (*s)->shader_catalog();
    if (!result)
        throw std::runtime_error(result.error().message);
    auto cat = *result;
    check((*s)->shader_catalog().value() == cat, "Rebuilt catalog");
    check(!(*s)->shader_catalog(stopped.get_token()), "Ignored cancellation on cache hit");
    for (auto& e : cat->issues)
        throw std::runtime_error(e);
    auto wall = (*s)->read_material("/Game/Environment/Asset/WorldMaterials/StoneBrickWall/M0/"
                                    "StoneBrickWall_B_M0_MI.StoneBrickWall_B_M0_MI");
    check(wall && wall->resources.size() == 6, "Missing StoneBrickWall");
    check(cat->archives.size() == 28 && cat->pipelines.size() == 1 && cat->packages.size() == 38062,
          "Unexpected shader catalog");
    auto& p = cat->pipelines.front();
    check(p.game == 6022148 && p.platform == 49 && p.toc == 267129 && p.states.size() == 667 &&
              std::ranges::count(p.states, 1, &PipelineState::kind) == 664,
          "Unexpected pipeline cache");
    auto find = [&](uint32_t key) -> const PipelineState& {
        auto it = std::ranges::find(p.states, key, &PipelineState::key);
        check(it != p.states.end(), "Missing PSO");
        return *it;
    };
    auto& first = find(2635452232u);
    auto& second = find(3465516236u);
    check(first.cull != second.cull && first.stages == second.stages &&
              first.stages.at(1) == "FDF9BECEB83DE98A70B0BC685F41ED55F143630A",
          "PSO variants");
    int maps = 0, wrappers = 0;
    for (auto& a : cat->archives)
        if (a.path.contains("SM6")) {
            for (auto& m : a.maps)
                for (int k = 0; k < 3; ++k)
                    if (m.hash == wall->resources[k]->hash) {
                        membership(*wall->resources[k], a, m, std::array{16, 17, 10}[k]);
                        maps |= 1 << k;
                    }
            for (size_t i = 0; i < a.shaders.size(); ++i) {
                auto& e = a.shaders[i];
                bool small = e.hash.starts_with("03782AC1DE18F2ED");
                if (!small && !e.hash.starts_with("1615ACEF7A76E5A6"))
                    continue;
                auto& group = a.groups.at(e.group);
                check(group.packed < group.unpacked, "Expected compressed group");
                ShaderArchive wrong{};
                wrong.container = a.container;
                wrong.groups.push_back(group);
                wrong.groups.front().chunk[8] ^= 1;
                check(!(*s)->read_group(wrong, 0), "Accepted altered chunk index");
                auto g = (*s)->read_group(a, e.group);
                if (!g)
                    throw std::runtime_error(g.error().message);
                auto bytes = g->member(a, i);
                auto w = read_wrapper(bytes);
                if (!w)
                    throw std::runtime_error(w.error());
                check(w->code_offset == (small ? 96 : 192) &&
                          w->code_size == (small ? 38776 : 38928) &&
                          w->bindings.size() == (small ? 2 : 13),
                      "Wrapper framing");
                check(!read_wrapper(bytes.first(bytes.size() - 1)) &&
                          !read_wrapper(bytes.first(42)),
                      "Accepted truncation");
                auto corrupt = std::vector<uint8_t>(bytes.begin(), bytes.end());
                corrupt[w->code_offset + 24] ^= 1;
                check(!read_wrapper(corrupt), "Accepted invalid container size");
                wrappers |= small ? 1 : 2;
            }
        }
    check(maps == 7 && wrappers == 3, "Missing SM6 controls");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
