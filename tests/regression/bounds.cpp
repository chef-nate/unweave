#include <iostream>
#include <stdexcept>
#include <unweave/asset.hpp>

using namespace unweave::asset;

namespace {
void check_slices() {
    Texture t{};
    t.format = "PF_B8G8R8A8";
    t.slices = 2;
    t.ordinal = 0;
    t.mips.push_back({.width = 1, .height = 1, .depth = 2});
    t.payload = {1, 2, 3, 4, 10, 20, 30, 40};
    auto second = decode(t, 1);
    if (!second || second->pixels != std::vector<uint8_t>{30, 20, 10, 40} || t.payload[4] != 10 ||
        decode(t, 2))
        throw std::runtime_error("Wrong slice, channel order or source mutation");
    t.payload.pop_back();
    if (decode(t, 0))
        throw std::runtime_error("Accepted truncated slice array");
    t.mips[0].width = t.mips[0].height = INT32_MAX;
    if (decode(t))
        throw std::runtime_error("Accepted overflowing surface dimensions");
}

void check_members() {
    ShaderArchive archive{};
    archive.groups.push_back({.unpacked = 4});
    archive.shaders = {{.offset = UINT32_MAX, .size = 2}, {.offset = 2, .size = 2}};
    ShaderPayload payload{.bytes = {1, 2, 3, 4}};
    try {
        payload.member(archive, 0);
        throw std::logic_error("Accepted overflowing shader range");
    } catch (const std::runtime_error&) {
    }
    auto tail = payload.member(archive, 1);
    if (tail.size() != 2 || tail.front() != 3 || tail.back() != 4)
        throw std::runtime_error("Rejected range damaged adjacent member");
}
} // namespace

int main() try {
    check_slices();
    check_members();
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
