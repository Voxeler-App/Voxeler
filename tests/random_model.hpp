#pragma once

#include <random>

#include "format/voxel_model.hpp"

namespace vxl {

inline VoxelModel random_model(Vec3i size, unsigned seed, int percent) {
    std::mt19937 rng(seed);
    VoxelModel m(size);
    for_each_cell(size, [&](Vec3i p) {
        if (static_cast<int>(rng() % 100) < percent) m.set(p, static_cast<uint8_t>(1 + rng() % 255));
    });
    return m;
}

}  // namespace vxl
