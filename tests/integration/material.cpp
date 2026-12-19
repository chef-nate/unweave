#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <unweave/run.hpp>

using namespace unweave::asset;
namespace {
Material read(Session& session, std::string_view path) {
    auto result = session.read_material(path);
    if (!result)
        throw std::runtime_error(result.error().message);
    auto& m = *result;
    if (m.identity.path != path || m.resources.size() != 6 || !m.issues.empty())
        throw std::runtime_error("Incomplete material " + m.identity.path);
    for (auto& r : m.resources)
        if (!r || r->map_id.empty() || r->frozen.empty() || !r->uniforms || !r->uniforms->layout ||
            r->uniforms->programs.empty() || r->uniforms->opcodes.empty())
            throw std::runtime_error("Incomplete resource " + m.identity.path);
    return std::move(m);
}
std::string diffuse(const Material& m) {
    for (auto& p : m.parameters)
        if (p.kind == ParameterKind::texture && p.key.name == "Diffuse A" && p.key.index == -1 &&
            p.key.association == 2 && p.key.number == 0)
            return p.texture.target.value().path;
    throw std::runtime_error("Missing diffuse identity");
}
} // namespace
int main(int argc, char** argv) try {
    auto r = unweave::arguments(argc, argv);
    if (!r)
        return 77;
    auto s = Session::open(r->inputs);
    if (!s)
        throw std::runtime_error(s.error().message);
    auto a = read(**s, "/Game/Environment/Infinity/WorldMaterials/Rock/M1/"
                       "Rock_M1_BasaltB_Blend_MI.Rock_M1_BasaltB_Blend_MI");
    auto b = read(**s, "/Game/Environment/Asset/Props/Rock/5/M1/"
                       "Rock_5_M1_BeachTileASmRocks_MI.Rock_5_M1_BeachTileASmRocks_MI");
    auto wall = read(**s, "/Game/Environment/Asset/WorldMaterials/StoneBrickWall/M0/"
                          "StoneBrickWall_B_M0_MI.StoneBrickWall_B_M0_MI");
    auto base = read(**s, a.parent.target.value().path);
    s->reset();
    auto& low = *a.resources[0];
    if (low.hash != "47B1DB399A2B6E11EA23583CC60317689B117B86" || low.quality != "Low" ||
        low.feature != "SM6" || low.hash != b.resources[0]->hash ||
        low.map_id == b.resources[0]->map_id || low.uniforms->programs.size() != 27 ||
        diffuse(a) == diffuse(b) || !diffuse(a).ends_with(".Rock_M1_BasaltC_DF") ||
        wall.resources[0]->hash != "49C2FCE8E6A73E7214801F9D5ABA34FAB954C964" || base.instance ||
        !base.cached || base.references.value().size() != 3)
        return 1;
    int uses = 0;
    for (auto& group : low.uniforms->textures)
        for (auto& expr : group)
            if (expr.index == 1 && (expr.key.name == "Diffuse A" || expr.key.name == "Diffuse B"))
                ++uses;
    return uses == 2 ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
