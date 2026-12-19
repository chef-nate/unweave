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
                 std::string_view hash, Stage stage, size_t size) {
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
                  result->bitcode.size == size && size == wrapper.dxil_size && result->psv &&
                  result->program->legacy_override && result->program->layout.contains("i8:32") &&
                  result->program->dxil == Version{1, 6},
              "Wrong DXIL range or import profile");
        for (auto& d : result->diagnostics)
            std::cerr << d << "\n";
        check(result->reflection.has_value() && result->diagnostics.empty(), "Expected clean STAT");
        auto& p = *result->program;
        check(p.entry == "Main" && p.validator && p.issues.empty() &&
                  std::ranges::all_of(p.resources,
                                      [](auto& r) { return r.name.empty() && !r.type.empty(); }),
              "Expected stripped executable names and typed resources");
        return std::move(*result);
    }
    throw std::runtime_error("Missing SM6 control");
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
} // namespace

int main() try {
    auto inputs = cook_inputs();
    if (!inputs)
        return 77;
    auto session = asset::Session::open(*inputs);
    if (!session)
        throw std::runtime_error(session.error().message);
    auto catalog = (*session)->shader_catalog().value();
    auto vs = control(**session, *catalog, "2353E9A0D9B4BA9C497F3E98DB28AF998983AE11",
                      Stage::vertex, 5980);
    auto ps = control(**session, *catalog, "FDF9BECEB83DE98A70B0BC685F41ED55F143630A", Stage::pixel,
                      6704);
    auto rocks = control(**session, *catalog, "1615ACEF7A76E5A6E8A9C903DFBF26FA84FC4C0D",
                         Stage::pixel, 7612);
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
    bindings(rocks);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
