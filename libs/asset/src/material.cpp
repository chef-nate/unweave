#include "host.hpp"
#include <bit>
#include <cstring>
#include <stdexcept>

namespace unweave::asset {
namespace {
// BinaryWriter uses little-endian scalars and 7-bit encoded UTF-8 lengths.
struct Reader {
    std::span<const uint8_t> input;
    std::span<const uint8_t> take(size_t size) {
        if (size > input.size())
            throw std::runtime_error("Truncated material record");
        auto result = input.first(size);
        input = input.subspan(size);
        return result;
    }
    uint8_t byte() { return take(1)[0]; }
    uint32_t word() {
        uint32_t value;
        std::memcpy(&value, take(4).data(), 4);
        if constexpr (std::endian::native == std::endian::big)
            value = std::byteswap(value);
        return value;
    }
    int number() { return std::bit_cast<int>(word()); }
    float real() { return std::bit_cast<float>(word()); }
    std::string text() {
        size_t n = 0;
        for (int shift = 0; shift <= 28; shift += 7) {
            auto b = byte();
            n |= size_t(b & 127) << shift;
            if (b < 128)
                return {reinterpret_cast<const char*>(take(n).data()), n};
        }
        throw std::runtime_error("Invalid string length");
    }
    std::vector<uint8_t> bytes() {
        auto v = take(word());
        return {v.begin(), v.end()};
    }
    template <class F> auto rows(F read) {
        auto count = word();
        if (count > input.size())
            throw std::runtime_error("Invalid material array count");
        std::vector<decltype(read())> result;
        result.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
            result.push_back(read());
        return result;
    }
    ObjectIdentity identity() { return {text(), text(), text(), number()}; }
    ObjectLink link() {
        ObjectLink r{number(), {}};
        if (byte())
            r.target = identity();
        return r;
    }
    ParameterKey key() { return {text(), number(), number(), number()}; }
    Parameter parameter(uint8_t tag) {
        Parameter p{};
        p.kind = ParameterKind(tag);
        p.key = key();
        p.legacy = text();
        p.guid = text();
        switch (p.kind) {
        case ParameterKind::scalar:
            p.value.emplace()[0] = real();
            break;
        case ParameterKind::vector:
            if (byte())
                for (auto& f : p.value.emplace())
                    f = real();
            break;
        case ParameterKind::texture:
            p.texture = link();
            break;
        case ParameterKind::static_switch:
            p.overrides = byte();
            p.value.emplace()[0] = byte();
            break;
        case ParameterKind::static_mask:
            p.overrides = byte();
            for (auto& f : p.value.emplace())
                f = byte();
            break;
        case ParameterKind::layers:
            p.overrides = byte();
            break;
        case ParameterKind::cached_texture:
            p.cache_slot = number();
            p.soft_path = text();
            break;
        default:
            throw std::runtime_error("Invalid parameter kind");
        }
        return p;
    }
    std::optional<MaterialResource> resource() {
        if (!byte())
            return {};
        MaterialResource r{text(), text(), text(), text(), text(), bytes(), {}};
        if (!byte())
            return r;
        auto& u = r.uniforms.emplace();
        u.defaults = bytes();
        u.numeric = rows([&] { return NumericExpression{key(), text(), number()}; });
        u.textures = rows([&] {
            return rows([&] { return TextureExpression{key(), number(), text(), number()}; });
        });
        if (byte())
            u.layout = BufferLayout{word(), word(), number(), number(),
                                    rows([&] { return BufferLayout::Member{number(), number()}; })};
        u.buffer_size = number();
        u.opcodes = bytes();
        u.names = rows([&] { return text(); });
        u.programs = rows([&] { return Uniforms::Program{word(), word(), number(), number()}; });
        u.fields = rows([&] { return Uniforms::Field{number(), number(), text()}; });
        return r;
    }
    void read(Material& m) {
        m.identity = identity();
        m.instance = byte();
        m.parent = link();
        m.static_permutation = byte();
        m.cached = byte();
        while (auto tag = byte())
            m.parameters.push_back(parameter(tag));
        if (auto n = number(); n >= 0) {
            auto& remap = m.remap.emplace();
            for (int i = 0; i < n; ++i)
                remap.push_back(number());
        }
        if (auto n = number(); n >= 0) {
            auto& refs = m.references.emplace();
            for (int i = 0; i < n; ++i)
                refs.push_back(link());
        }
        m.resources = rows([&] { return resource(); });
        m.issues = rows([&] { return text(); });
        if (!input.empty())
            throw std::runtime_error("Trailing material data");
        for (auto& r : m.resources)
            if (r && r->uniforms) {
                auto& u = *r->uniforms;
                for (auto& p : u.programs)
                    if (uint64_t(p.offset) + p.size > u.opcodes.size() ||
                        (p.field >= 0 &&
                         (p.count < 0 || size_t(p.field) + p.count > u.fields.size()))) {
                        m.issues.emplace_back("Invalid preshader range in " + r->hash);
                        break;
                    }
            }
    }
};
int receive(void* context, const uint8_t* data, int length) noexcept {
    auto& m = *static_cast<Material*>(context);
    try {
        Reader{{data, size_t(length)}}.read(m);
        return 0;
    } catch (...) {
        return -1;
    }
}
} // namespace
std::expected<Material, Error> Session::read_material(std::string_view path) {
    if (path.empty() || path.size() > INT32_MAX || path.contains('\0'))
        return std::unexpected(Error{Stage::reading, "Invalid material path"});
    PathView view{reinterpret_cast<const char8_t*>(path.data()), int(path.size())};
    Material material{};
    std::array<char, 2048> error{};
    std::lock_guard guard(provider_mutex);
    if (bridge().material(handle_, &view, &material, receive, error.data(), error.size()))
        return std::unexpected(Error{Stage::reading, error.data()});
    return material;
}
} // namespace unweave::asset
