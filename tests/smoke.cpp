#include <bit>
#include <cstdint>

int main() { return std::byteswap(std::uint32_t{0x12345678}) == 0x78563412 ? 0 : 1; }
