#include "reader.hpp"
namespace unweave::asset {
namespace {
struct MaterialReader : Reader {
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
            p.layer_key = text();
            break;
        default:
            throw std::runtime_error("Invalid parameter kind");
        }
        return p;
    }
    FrozenMetadata metadata() {
        FrozenMetadata m{};
        m.alignment = number();
        m.flags = word();
        auto integers = [&] { return rows([&] { return number(); }); };
        auto hashes = [&] { return rows([&] { return wide(); }); };
        auto names = [&] { return rows([&] { return FrozenMetadata::Name{text(), integers()}; }); };
        m.script = names();
        m.minimal = names();
        m.vtables = rows([&] {
            return FrozenMetadata::VTable{wide(),
                                          rows([&] { return std::array{number(), number()}; })};
        });
        m.types = hashes();
        m.factories = hashes();
        m.dependencies = rows([&] { return FrozenMetadata::Dependency{text(), word(), text()}; });
        auto slot = [&] {
            FrozenSlot s{number(), {}};
            if (byte())
                s.shader = FrozenShader{wide(),
                                        number(),
                                        number(),
                                        word(),
                                        word(),
                                        number(),
                                        hashes(),
                                        integers(),
                                        rows([&] {return FrozenShader::Binding{number(),number(),number()}; })};
            return s;
        };
        auto group = [&](std::optional<uint64_t> vf) {
            return FrozenMap{vf, rows(slot),
                             rows([&] { return FrozenMap::Pipeline{wide(), rows(slot)}; })};
        };
        m.root = group({});
        m.meshes = rows([&] { return group(wide()); });
        return m;
    }
    std::optional<MaterialResource> resource() {
        if (!byte())
            return {};
        MaterialResource r{text(), text(), text(), text(), text(), bytes(), {}, {}};
        if (byte())
            r.metadata = metadata();
        if (!byte())
            return r;
        auto& u = r.uniforms.emplace();
        u.collections = rows([&] { return text(); });
        u.virtual_stacks = rows([&] {
            Uniforms::VirtualStack stack{};
            stack.layers = word();
            for (auto& i : stack.indices)
                i = number();
            stack.preallocated = number();
            return stack;
        });
        u.defaults = bytes();
        u.numeric = rows([&] { return NumericExpression{key(), text(), number()}; });
        u.textures = rows([&] {
            return rows([&] { return TextureExpression{key(), number(), text(), number()}; });
        });
        if (byte())
            u.layout = BufferLayout{text(), number(), word(), word(), number(), number(), rows([&] {
                                        return BufferLayout::Member{number(), number()};
                                    })};
        u.buffer_size = number();
        u.opcodes = bytes();
        u.name_offsets = rows([&] { return word(); });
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
        for (auto slot = byte(); slot != 255; slot = byte()) {
            using enum CachedDefault::Kind;
            auto& d = m.defaults.emplace_back();
            d.kind = CachedDefault::Kind(slot);
            d.key = key();
            switch (d.kind) {
            case scalar:
                d.value = real();
                break;
            case vector:
                d.value = Float4{real(), real(), real(), real()};
                break;
            case double_vector:
                for (auto& x : d.value.emplace<std::array<double, 4>>())
                    x = std::bit_cast<double>(wide());
                break;
            case static_switch:
                d.value = bool(byte());
                break;
            case texture:
            case font:
            case runtime_virtual:
            case sparse_volume:
                d.value = text();
                break;
            default:
                throw std::runtime_error("Invalid cached parameter kind");
            }
            if (byte()) {
                if (d.kind == static_switch)
                    d.dynamic_switch = bool(byte());
                else if (d.kind == font)
                    d.font_page = number();
                else
                    d.primitive_index = number();
            }
        }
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
        read_fields(m.properties, *this);
        auto check_link = [&](const ObjectLink& ref) {
            if (ref.package_index && !ref.target)
                m.issues.push_back("Unresolved texture index " + std::to_string(ref.package_index));
        };
        for (auto& parameter : m.parameters)
            if (parameter.kind == ParameterKind::texture)
                check_link(parameter.texture);
        if (m.references)
            for (auto& ref : *m.references)
                check_link(ref);
        if (m.static_permutation && m.resources.empty())
            m.issues.emplace_back("Static permutation has no readable shader resources");
        for (auto& field : m.properties)
            if (!field.unsupported.empty())
                m.issues.push_back("Unsupported " + field.unsupported + " field " + field.name);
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
        MaterialReader{{{data, size_t(length)}}}.read(m);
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
