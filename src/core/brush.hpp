#pragma once

#include <array>
#include <optional>
#include <span>
#include <vector>

#include "format/voxel_model.hpp"

namespace vxl {

using Boxes = std::vector<Box>;

inline constexpr int kMaxBrushSize = 256;

// Around the origin. Even diameters reach one cell further down than up.
Boxes cube_boxes(int diameter);
Boxes ball_boxes(int diameter);
// The cells of a straight line, ends included.
std::vector<Vec3i> line_cells(Vec3i a, Vec3i b);

// Marks are a model of the same size, with 1 where a cell is meant.
// Voxels sharing the clicked face's plane, 4-connected, exposed along `normal`.
VoxelModel face_marks(const VoxelModel& model, Vec3i cell, Vec3i normal);
// 6-connected voxels of the clicked color.
VoxelModel region_marks(const VoxelModel& model, Vec3i cell);
VoxelModel color_marks(const VoxelModel& model, uint8_t color);
// Everything that is not empty, as runs along x.
Boxes runs_of(const VoxelModel& model);

// What a brush leaves behind: boxes filled with copies of a tile. A single color is a tile of one cell.
struct Print {
    Boxes boxes;
    VoxelModel tile;  // color 0 leaves a cell alone
    Vec3i origin{};   // of one copy
};
Print colored(Boxes boxes, uint8_t color);
Print moved(Print print, Vec3i delta);
std::optional<Box> bounds_of(std::span<const Print> prints);
// Adds the reflection across each enabled axis' mid-plane.
std::vector<Print> with_mirrors(Print print, Vec3i model_size, std::array<bool, 3> axes);

VoxelModel add(const VoxelModel& model, std::span<const Print> prints);
VoxelModel paint(const VoxelModel& model, std::span<const Print> prints);
VoxelModel erase(const VoxelModel& model, std::span<const Print> prints);
VoxelModel marked(const VoxelModel& marks, std::span<const Print> prints);

}  // namespace vxl
