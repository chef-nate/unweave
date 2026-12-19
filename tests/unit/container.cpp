#include "shader_fixture.hpp"
#include <dxbc.hpp>
#include <iostream>

using namespace fixture;
using unweave::dxbc::read;
void reject(std::span<const uint8_t> data, bool unsupported = false) {
    try {
        read(data);
    } catch (const unweave::dxbc::Unsupported&) {
        check(unsupported, "Expected malformed container");
        return;
    } catch (const std::runtime_error&) {
        check(!unsupported, "Expected unsupported profile");
        return;
    }
    throw std::runtime_error("Accepted invalid DXBC");
}

int main() try {
    auto code = program(Bytes{0x42, 0x43, 0xc0, 0xde});
    auto data = container({{"DXIL", code}, {"PSV0", {1, 2, 3, 4}}});
    for (size_t n = 0; n < data.size(); ++n)
        reject(std::span(data).first(n));
    for (auto [offset, value] : std::initializer_list<std::pair<int, uint32_t>>{{28, UINT32_MAX},
                                                                                {32, 39},
                                                                                {36, 77},
                                                                                {44, UINT32_MAX},
                                                                                {52, 6},
                                                                                {56, 0},
                                                                                {64, 12},
                                                                                {64, UINT32_MAX},
                                                                                {68, 3},
                                                                                {68, 8},
                                                                                {72, 0}}) {
        auto bad = data;
        set(bad, offset, value);
        reject(bad);
    }
    reject(container({{"DXIL", code}, {"DXIL", code}}));
    reject(container({{"SHDR", {}}, {"DXIL", code}}));
    reject(container({{"SHEX", {}}}), true);
    set(data, 32, 76);
    set(data, 36, 40);
    for (int i = 0; i < 4; ++i) {
        auto view = std::span(data).subspan(i);
        auto result = read(view);
        check(result.executable.offset == 72 &&
                  result.executable.bitcode.data() == view.data() + 72 &&
                  result.parts.back().tag == "PSV0",
              "Wrong relative range");
        data.insert(data.begin(), 0);
    }
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
