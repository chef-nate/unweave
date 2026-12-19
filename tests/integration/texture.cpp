#include <algorithm>
#include <bit>
#include <iostream>
#include <stdexcept>
#include <unweave/run.hpp>

using namespace unweave::asset;
namespace {
void check(bool ok, const std::string& path) {
    if (!ok)
        throw std::runtime_error(path);
}
void verify(Session& session, const std::string& path, std::string_view format, int width,
            int height, size_t length, bool srgb, std::vector<uint8_t> first,
            std::vector<uint8_t> last) {
    auto info = session.read_texture(path);
    check(info.has_value(), info ? path : info.error().message);
    check(info->identity.path == path && !info->identity.container.empty() &&
              info->payload.empty() && !info->ordinal && !decode(*info) && info->format == format &&
              info->srgb == srgb && info->width == width && info->height == height &&
              info->mips.size() == std::bit_width(unsigned(width)),
          path);
    auto top = session.read_texture(path, 0);
    check(top && top->payload.size() == length && top->mips.front().disk_size == length, path);
    auto image = decode(*top);
    check(image && image->width == width && image->height == height &&
              std::ranges::starts_with(image->pixels, first),
          path);
    auto tail = session.read_texture(path, info->mips.size() - 1);
    check(tail && tail->mips.back().bulk_flags == 72 && tail->mips.back().width == 1, path);
    auto pixel = decode(*tail);
    check(pixel && pixel->pixels == last, path);
    if (info->cube) {
        check(info->slices == 6 && image->layout == PixelLayout::rgba16f && !decode(*top, 6), path);
        for (size_t face = 0; face < 6; ++face) {
            auto d = decode(*top, face);
            check(
                d && d->pixels.size() == length / 6 &&
                    std::ranges::equal(
                        d->pixels, std::span(top->payload).subspan(face * length / 6, length / 6)),
                path);
        }
    } else
        check(top->mips.front().bulk_flags == 66817, path);
    top->payload.pop_back();
    check(!decode(*top) && !session.read_texture(path, info->mips.size()), path);
}
} // namespace
int main(int argc, char** argv) try {
    auto r = unweave::arguments(argc, argv);
    if (!r)
        return 77;
    auto s = Session::open(r->inputs);
    if (!s)
        throw std::runtime_error(s.error().message);
    auto& session = **s;
    const std::string registry = "/Game/Maps/Ascent/Ascent_Art_A_BuiltData.Ascent_Art_A_BuiltData:";
    verify(session, registry + "AOMaterialMask0_14", "PF_BC4", 1024, 512, 262144, false, {0}, {57});
    verify(session, registry + "HQ_Lightmap0_14", "PF_DXT5", 1024, 1024, 1048576, false,
           {113, 207, 194, 172}, {153, 193, 118, 164});
    auto basalt = [](std::string suffix) {
        auto name = "Rock_M1_BasaltC_" + suffix;
        return "/Game/Environment/Infinity/WorldMaterials/Rock/M1/" + name + "." + name;
    };
    verify(session, basalt("DF"), "PF_DXT5", 1024, 1024, 1048576, true, {118, 109, 104, 69},
           {123, 114, 107, 136});
    verify(session, basalt("NM"), "PF_BC5", 512, 512, 262144, false, {121, 114}, {127, 127});
    verify(session, basalt("MRA"), "PF_DXT1", 1024, 1024, 524288, false, {0, 158, 239, 255},
           {0, 141, 247, 255});
    verify(session,
           "/Game/Environment/Ascent/Textures/AscentSkyMixSmall_CubeMap.AscentSkyMixSmall_CubeMap",
           "PF_FloatRGBA", 32, 32, 49152, true, {72, 52, 206, 53, 204, 58, 0, 60},
           {72, 52, 86, 53, 204, 58, 0, 60});
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
