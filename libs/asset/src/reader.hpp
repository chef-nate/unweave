#pragma once
#include "host.hpp"
#include <bit>
#include <cstring>
#include <stdexcept>

namespace unweave::asset {

// BinaryWriter uses little-endian scalars and 7-bit encoded UTF-8 lengths.
struct Reader {
    std::span<const uint8_t> input;
    std::span<const uint8_t> take(size_t size) {
        if (size > input.size())
            throw std::runtime_error("Truncated binary record");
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
    uint64_t wide() {
        uint64_t v = word();
        return v | (uint64_t(word()) << 32);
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
            throw std::runtime_error("Invalid bridge array count");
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
};
void read_lighting(Level&, SceneKind, int, Reader);
} // namespace unweave::asset
