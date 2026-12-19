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
        return std::move(*result);
    }
    throw std::runtime_error("Missing SM6 control");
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
              input->exclusive_mask == 3,
          "Missing TEXCOORD4.xy");
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
