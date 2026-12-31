#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "scene.hpp"

namespace vxl {

inline constexpr int kBrickSize = 8;
inline constexpr uint32_t kBrickOccupied = 0x80000000u;
inline constexpr size_t kMaxBricks = size_t{1} << 19;
// Along one side, as much as a 3D texture of Metal holds.
inline constexpr int kMaxBrickSide = 2048;

struct Texel {
    uint8_t color = 0;
    // 1 on a highlighted voxel. In an empty cell, how many more cells wide the empty block around it is: 0, 1 or 3.
    uint8_t mark = 0;
    friend bool operator==(const Texel&, const Texel&) = default;
};
using Brick = std::array<Texel, 512>;

// Sparse grid for GPU traversal. Index cells hold kBrickOccupied | brick id, or for empty bricks
// how many bricks around them are empty as well, or fewer, which rays may skip.
struct BrickMap {
    Vec3i origin;  // world cell of the grid's first cell
    Vec3i bricks;
    std::vector<uint32_t> index;
    std::vector<Brick> atlas;
};

// Skips hidden objects.
BrickMap brickmap_of_instances(const Document& doc, std::span<const Instance> instances);
BrickMap brickmap_of_model(const VoxelModel& model);
Texel texel_at(const BrickMap& map, Vec3i local_cell);
uint8_t color_at(const BrickMap& map, Vec3i local_cell);  // 0 outside of the map as well

// Where a brick sits in the atlas texture. Neighboring ids share a column, so they upload as one block.
inline constexpr int kAtlasDepth = 128;  // bricks per column
inline constexpr int kAtlasRow = 64;     // columns per row
Vec3i atlas_cell(uint32_t brick);
Vec3i atlas_size(size_t bricks);

// The bricks of one model, kept in step by rebuilding only those that differ.
class ModelBricks {
public:
    struct Change {
        std::optional<Box> index;      // the entries that may differ
        std::vector<uint32_t> bricks;  // ids, ascending
    };
    // `marks` has the model's size and is not 0 on highlighted voxels. Both may be null.
    Change show(ModelPtr model, ModelPtr marks);
    const BrickMap& map() const { return map_; }

private:
    ModelPtr model_, marks_;
    BrickMap map_{{}, {1, 1, 1}, {1}, {}};
    std::vector<uint32_t> unused_;
};

}  // namespace vxl
