#include "cook.hpp"
#include <algorithm>
#include <bit>
#include <future>
#include <iostream>
#include <stdexcept>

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
// Optional real-cook comparison. The provider is closed before the first decode.
void compare_workers(std::unique_ptr<Session> session) {
    std::vector<Texture> batch;
    {
        auto map = unweave::run(*session, {.world = "/Game/Maps/Ascent/Ascent.Ascent",
                                           .until = unweave::Endpoint::extract});
        check(!map.error && !map.progress.failed_assets && map.progress.placements == 9983,
              "Ascent selection failed");
        std::vector<std::string_view> paths;
        for (auto& [path, t] : map.textures)
            if (t && t->format == "PF_DXT5" && t->slices == 1 && !t->mips.empty() &&
                t->mips[0].width == 1024 && t->mips[0].height == 1024)
                paths.push_back(path);
        std::ranges::sort(paths);
        check(paths.size() >= 8, "Expected eight Ascent DXT5 textures");
        for (auto path : std::span(paths).first(8)) {
            auto texture = session->read_texture(path, 0);
            if (!texture)
                throw std::runtime_error(texture.error().message);
            batch.push_back(std::move(*texture));
        }
    }
    session.reset();
    auto surface = [&](size_t i) {
        auto image = decode(batch[i]);
        if (!image)
            throw std::runtime_error(image.error().message);
        check(image->layout == PixelLayout::rgba8 && image->width == 1024 &&
                  image->height == 1024 && image->pixels.size() == 4194304,
              batch[i].identity.path);
        return std::move(image->pixels);
    };
    std::vector<std::vector<uint8_t>> reference;
    for (size_t i = 0; i < batch.size(); ++i)
        reference.push_back(surface(i));
    for (bool parallel : {false, true, true, false}) {
        std::array<std::vector<uint8_t>, 8> decoded;
        auto start = std::chrono::steady_clock::now();
        if (parallel) {
            std::vector<std::future<std::vector<uint8_t>>> work;
            for (size_t i = 1; i < batch.size(); ++i)
                work.push_back(std::async(std::launch::async, surface, i));
            decoded[0] = surface(0);
            for (size_t i = 1; i < batch.size(); ++i)
                decoded[i] = work[i - 1].get();
        } else {
            for (size_t i = 0; i < batch.size(); ++i)
                decoded[i] = surface(i);
        }
        auto elapsed =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        check(std::ranges::equal(decoded, reference), "Decoded pixels changed with worker count");
        std::cout << (parallel ? 8 : 1) << " workers, 32 MiB decoded in " << elapsed.count()
                  << " ms\n";
    }
}
} // namespace
int main(int argc, char** argv) try {
    bool workers = argc == 2 && std::string_view(argv[1]) == "workers";
    if (!workers && argc != 1)
        return 1;
    auto inputs = cook_inputs();
    if (!inputs)
        return 77;
    auto s = Session::open(*inputs);
    if (!s)
        throw std::runtime_error(s.error().message);
    if (workers) {
        compare_workers(std::move(*s));
        return 0;
    }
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
