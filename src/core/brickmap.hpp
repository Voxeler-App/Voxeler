#pragma once

#include <cstdint>
#include <vector>

#include "document.hpp"

namespace vxl {

inline constexpr int kBrickSize = 8;
inline constexpr int kAtlasBricks = 64;  // bricks per atlas row and column
inline constexpr uint32_t kBrickOccupied = 0x80000000u;

struct Texel {
    uint8_t color = 0;
    uint8_t highlighted = 0;
};

// Sparse grid for GPU traversal. Index cells hold kBrickOccupied | brick id, or for empty bricks
// the Chebyshev distance to the nearest occupied one, which rays may skip.
struct BrickMap {
    Vec3i origin;  // world cell of the grid's first cell
    Vec3i bricks;
    std::vector<uint32_t> index;
    Vec3i atlas_size;  // in texels
    std::vector<Texel> atlas;
    int brick_count = 0;
};

BrickMap brickmap_of_model(const VoxelModel& model, const std::vector<uint8_t>& highlight_mask);
BrickMap brickmap_of_scene(const Document& doc, int frame, const std::vector<int>& highlighted_nodes);
Texel texel_at(const BrickMap& map, Vec3i local_cell);

}  // namespace vxl
