#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace unweave::dxbc {
using Bytes = std::span<const uint8_t>;
struct Unsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Part {
    std::string_view tag;
    size_t offset;
    Bytes bytes;
};
struct Program {
    uint32_t stage, model, version;
    size_t offset;
    Bytes bitcode;
};
// All spans and tags borrow the input. Offsets are relative to the DXBC start.
struct Container {
    std::vector<Part> parts;
    Program executable;
};
uint32_t word(Bytes, size_t offset);
Program program(const Part&);
Container read(Bytes);
} // namespace unweave::dxbc
