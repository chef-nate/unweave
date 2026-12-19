#include "dxbc.hpp"
#include <algorithm>
#include <bit>
#include <cstring>

namespace unweave::dxbc {
uint32_t word(Bytes data, size_t offset) {
    if (offset > data.size() || data.size() - offset < 4)
        throw std::runtime_error("Truncated DXBC word");
    uint32_t value;
    std::memcpy(&value, data.data() + offset, 4);
    if constexpr (std::endian::native == std::endian::big)
        return std::byteswap(value);
    return value;
}

Program program(const Part& part) {
    auto data = part.bytes;
    auto profile = word(data, 0);
    if (word(data, 4) * 4ULL != data.size() || word(data, 8) != 0x4c495844 || (profile & 0xff00))
        throw std::runtime_error("Invalid DXIL program header");
    auto version = word(data, 12);
    // BitcodeOffset is relative to the nested bitcode header, after two words.
    auto start = 8ULL + word(data, 16);
    auto size = word(data, 20);
    if (start < 24 || size < 4 || size % 4 || start + size > data.size())
        throw std::runtime_error("Invalid DXIL bitcode range");
    if (word(data, start) != 0xdec04342)
        throw std::runtime_error("Missing bitcode header");
    if (profile >> 16 > 15)
        throw Unsupported("Unknown DXIL shader stage");
    return {profile >> 16, profile & 255, version, part.offset + size_t(start),
            data.subspan(start, size)};
}

Container read(Bytes data) {
    if (word(data, 0) != 0x43425844 || word(data, 24) != data.size())
        throw std::runtime_error("Invalid DXBC magic or length");
    auto count = word(data, 28);
    if (count > (data.size() - 32) / 4)
        throw std::runtime_error("Truncated DXBC part table");
    size_t end = 32;
    std::vector<uint32_t> offsets;
    for (uint32_t i = 0; i < count; ++i, end += 4)
        offsets.push_back(word(data, end));
    std::ranges::sort(offsets);
    Container result{};
    const Part* code = nullptr;
    result.parts.reserve(count);
    for (auto offset : offsets) {
        if (offset != end || data.size() - end < 8)
            throw std::runtime_error("DXBC part overlap, gap or truncated header");
        auto size = word(data, end + 4);
        std::string_view tag(reinterpret_cast<const char*>(data.data() + end), 4);
        end += 8;
        if (size > data.size() - end)
            throw std::runtime_error("Truncated DXBC part");
        auto& part = result.parts.emplace_back(tag, end, data.subspan(end, size));
        end += size;
        if (tag == "DXIL" || tag == "SHDR" || tag == "SHEX") {
            if (code)
                throw std::runtime_error("Multiple DXBC programs");
            code = &part;
        }
    }
    if (!code || end != data.size())
        throw std::runtime_error("Missing program or trailing DXBC bytes");
    if (code->tag != "DXIL")
        throw Unsupported("Legacy DXBC program");
    result.executable = program(*code);
    if (word(data, 20) != 1)
        throw Unsupported("Unknown DXBC version");
    return result;
}
} // namespace unweave::dxbc
