#include "host.hpp"
#include <algorithm>
#include <stdexcept>

namespace unweave::asset {
namespace {
int receive(void* context, const TextureInfo* t, const Mip* mips) noexcept {
    try {
        auto& result = *static_cast<Texture*>(context);
        result.identity = {copy_text(t->path), copy_text(t->type), copy_text(t->container),
                           t->index};
        result.format = copy_text(t->format);
        result.compression = copy_text(t->compression);
        result.filter = copy_text(t->filter);
        result.group = copy_text(t->group);
        result.address = {copy_text(t->x), copy_text(t->y), copy_text(t->z)};
        result.width = t->width;
        result.height = t->height;
        result.slices = t->slices;
        result.first_serialized = t->first;
        result.srgb = t->srgb;
        result.cube = t->cube;
        result.virtual_texture = t->vt;
        if (t->count)
            result.mips.assign(mips, mips + t->count);
        if (t->length)
            result.payload.assign(t->bytes, t->bytes + t->length);
        return 0;
    } catch (...) {
        return -1;
    }
}
struct Format {
    std::string_view name;
    int bc;
    size_t unit, pixel;
    PixelLayout layout;
};
constexpr Format formats[]{
    {"PF_DXT1", 1, 8, 4, PixelLayout::rgba8},       {"PF_DXT3", 2, 16, 4, PixelLayout::rgba8},
    {"PF_DXT5", 3, 16, 4, PixelLayout::rgba8},      {"PF_BC4", 4, 8, 1, PixelLayout::r8},
    {"PF_BC5", 5, 16, 2, PixelLayout::rg8},         {"PF_BC6H", 6, 16, 6, PixelLayout::rgb16f},
    {"PF_BC7", 7, 16, 4, PixelLayout::rgba8},       {"PF_G8", 0, 1, 1, PixelLayout::r8},
    {"PF_B8G8R8A8", 0, 4, 4, PixelLayout::rgba8},   {"PF_R8G8B8A8", 0, 4, 4, PixelLayout::rgba8},
    {"PF_FloatRGBA", 0, 8, 8, PixelLayout::rgba16f}};
} // namespace
std::expected<Texture, Error> Session::read_texture(std::string_view path,
                                                    std::optional<size_t> ordinal) {
    if (path.empty() || path.size() > INT32_MAX || path.contains('\0') ||
        ordinal.value_or(0) > INT32_MAX)
        return std::unexpected(Error{Stage::reading, "Invalid texture path or mip"});
    PathView view{reinterpret_cast<const char8_t*>(path.data()), static_cast<int>(path.size())};
    Texture texture{};
    texture.ordinal = ordinal;
    std::array<char, 2048> error{};
    std::lock_guard guard(provider_mutex);
    if (bridge().texture(handle_, &view, ordinal ? static_cast<int>(*ordinal) : -1,
                         sizeof(TextureInfo), sizeof(Mip), &texture, receive, error.data(),
                         error.size()))
        return std::unexpected(Error{Stage::reading, error.data()});
    return texture;
}
std::expected<Image, Error> decode(const Texture& texture, size_t slice) {
    auto fail = [&](std::string message) {
        return std::unexpected(
            Error{Stage::reading, texture.identity.path + " " + texture.format + ": " + message});
    };
    if (texture.virtual_texture)
        return fail("Virtual texture tiles unsupported");
    if (!texture.ordinal || *texture.ordinal >= texture.mips.size())
        return fail("No selected mip");
    auto& m = texture.mips[*texture.ordinal];
    auto f = std::ranges::find(formats, texture.format, &Format::name);
    if (f == std::end(formats))
        return fail("Unsupported pixel format");
    if (m.width <= 0 || m.height <= 0 || texture.slices <= 0 || slice >= size_t(texture.slices) ||
        (m.depth != 1 && m.depth != texture.slices))
        return fail("Invalid or unsupported mip dimensions or slice");
    size_t w = m.width, h = m.height;
    if (w > INT32_MAX / f->pixel / h)
        return fail("Surface exceeds decoder capacity");
    size_t length = (f->bc ? ((w + 3) / 4) * ((h + 3) / 4) : w * h) * f->unit;
    if (length > INT32_MAX || texture.payload.size() % length ||
        texture.payload.size() / length != size_t(texture.slices))
        return fail("Unexpected mip byte count");
    auto data = texture.payload.data() + slice * length;
    Image image{m.width, m.height, f->layout, {}};
    auto& pixels = image.pixels;
    if (f->bc) {
        pixels.resize(w * h * f->pixel);
        std::array<char, 2048> error{};
        try {
            if (bridge().decode_blocks(f->bc, m.width, m.height, data, int(length), pixels.data(),
                                       int(pixels.size()), error.data(), error.size()))
                return fail(error.data());
        } catch (const std::exception& e) {
            return fail(e.what());
        }
    } else {
        pixels.assign(data, data + length);
        if (texture.format == "PF_B8G8R8A8")
            for (size_t i = 0; i < length; i += 4)
                std::swap(pixels[i], pixels[i + 2]);
    }
    return image;
}
} // namespace unweave::asset
