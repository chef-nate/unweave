#include "reader.hpp"
#include <stdexcept>
namespace unweave::asset {
void read_lighting(Level& level, SceneKind kind, int index, Reader r) {
    auto pair = [&] { return UV{r.real(), r.real()}; };
    auto coord = [&]() -> std::optional<UV> {
        if (r.byte())
            return pair();
        return {};
    };
    auto vector = [&] { return Float4{r.real(), r.real(), r.real(), r.real()}; };
    if (kind == SceneKind::environment) {
        auto& fields = level.environment[index];
        while (!r.input.empty()) {
            auto& field = fields.emplace_back();
            field.name = r.text();
            field.index = r.number();
            switch (r.byte()) {
            case 0:
                field.unsupported = r.text();
                break;
            case 1:
                field.value = r.real();
                break;
            case 2:
                field.value = bool(r.byte());
                break;
            case 3:
                field.value = r.number();
                break;
            case 4:
                field.value = vector();
                break;
            case 5: {
                auto red = r.byte(), green = r.byte(), blue = r.byte();
                field.value = Color{blue, green, red, r.byte()};
                break;
            }
            case 6:
                field.value = r.link();
                break;
            case 8:
                field.value = Vector3{r.real(), r.real(), r.real()};
                break;
            case 7:
                field.value = r.text();
                break;
            default:
                throw std::runtime_error("Invalid environment value");
            }
        }
        return;
    }
    auto guids = [&] { return r.rows([&] { return r.text(); }); };
    auto textures = [&] { return r.rows([&] { return r.link(); }); };
    auto channels = [&] {
        ShadowChannels c;
        c.valid = r.rows([&] { return r.byte(); });
        if (r.byte())
            c.penumbra = vector();
        return c;
    };
    level.registry = r.link();
    auto count = r.word();
    for (uint32_t i = 0; i < count; ++i) {
        auto [it, ok] = level.builds.try_emplace(r.text());
        if (!ok)
            throw std::runtime_error("Repeated build GUID");
        auto& b = it->second;
        b.light_type = r.text();
        b.lights = guids();
        if (b.light_type == "FLightMap2D")
            b.lightmap = Lightmap{coord(),  coord(),  textures(),     textures(),     r.link(),
                                  r.link(), r.link(), r.rows(vector), r.rows(vector), channels()};
        b.shadow_type = r.text();
        b.shadow_lights = guids();
        if (b.shadow_type == "FShadowMap2D")
            b.shadow = ShadowMap{coord(), coord(), r.link(), channels()};
        b.irrelevant = guids();
        b.instances = r.rows([&] { return MeshBuild::Bias{pair(), pair()}; });
    }
    if (!r.input.empty())
        throw std::runtime_error("Trailing registry bytes");
}
} // namespace unweave::asset
