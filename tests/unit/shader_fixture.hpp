#pragma once
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fixture {
using Bytes = std::vector<uint8_t>;
// Assemble authored cases in memory for the public byte-span API.
inline constexpr auto native =
    "e-m:e-p:32:32-i1:32-i8:8-i16:16-i32:32-i64:64-f16:16-f32:32-f64:64-n8:16:32:64";
Bytes assemble(std::string source, std::string layout = native);
void trace_tests();
inline void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
inline void set(Bytes& bytes, size_t offset, uint32_t value) {
    for (int i = 0; i < 4; ++i)
        bytes.at(offset + i) = uint8_t(value >> (8 * i));
}
inline Bytes program(std::span<const uint8_t> bitcode, uint32_t profile = 0x66) {
    Bytes data(24);
    data.insert(data.end(), bitcode.begin(), bitcode.end());
    set(data, 0, profile);
    set(data, 4, data.size() / 4);
    set(data, 8, 0x4c495844);
    set(data, 12, 0x100 | (profile & 15));
    set(data, 16, 16);
    set(data, 20, bitcode.size());
    return data;
}
inline Bytes container(std::initializer_list<std::pair<std::string_view, Bytes>> parts) {
    Bytes data(32 + parts.size() * 4);
    set(data, 0, 0x43425844);
    set(data, 20, 1);
    set(data, 28, parts.size());
    size_t offset = 32;
    for (auto& [tag, payload] : parts) {
        set(data, offset, data.size());
        offset += 4;
        data.insert(data.end(), tag.begin(), tag.end());
        data.resize(data.size() + 4);
        set(data, data.size() - 4, payload.size());
        data.insert(data.end(), payload.begin(), payload.end());
    }
    set(data, 24, data.size());
    return data;
}
} // namespace fixture
