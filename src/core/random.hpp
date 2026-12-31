#pragma once

#include <cstdint>

namespace vxl {

// The same for the same cell, on every platform.
inline uint32_t hash(int x, int y, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ static_cast<uint32_t>(z) * 0xcb1ab31fu;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12)) * 0x297a2d39u;
    return h ^ (h >> 15);
}
// From 0 to below 1.
inline float unit(uint32_t h) { return static_cast<float>(h >> 8) / 16777216.0f; }

}  // namespace vxl
