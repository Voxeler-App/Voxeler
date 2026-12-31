#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace vxl {

inline constexpr std::array<uint32_t, 256> kCrcTable = [] {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int bit = 0; bit < 8; ++bit) c = c & 1 ? 0xedb88320u ^ c >> 1 : c >> 1;
        table[i] = c;
    }
    return table;
}();

// CRC-32 as in PNG and zip. Goes on from the bytes before when given their checksum.
constexpr uint32_t crc32(std::span<const std::byte> bytes, uint32_t before = 0) {
    uint32_t c = ~before;
    for (const std::byte b : bytes) c = kCrcTable[(c ^ std::to_integer<uint32_t>(b)) & 0xff] ^ c >> 8;
    return ~c;
}

}  // namespace vxl
