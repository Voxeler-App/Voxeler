#pragma once

#include <array>
#include <span>
#include <vector>

#include "voxel_model.hpp"

namespace vxl {

using Cells = std::vector<Vec3i>;

Cells box_cells(Vec3i a, Vec3i b);
Cells line_cells(Vec3i a, Vec3i b);
Cells cube_cells(Vec3i center, int diameter);
Cells ball_cells(Vec3i center, int diameter);
// Voxels sharing the clicked face's plane, 4-connected, exposed along `normal`.
Cells face_cells(const VoxelModel& model, Vec3i cell, Vec3i normal);
// 6-connected voxels of the clicked color.
Cells region_cells(const VoxelModel& model, Vec3i cell);
Cells color_cells(const VoxelModel& model, uint8_t color);

Cells offset_cells(std::span<const Vec3i> cells, Vec3i delta);
Cells stamp_along(std::span<const Vec3i> centers, std::span<const Vec3i> stamp);
// Adds the reflection of every cell across each enabled axis' mid-plane.
Cells mirror_cells(std::span<const Vec3i> cells, Vec3i size, std::array<bool, 3> axes);

VoxelModel attach(const VoxelModel& model, std::span<const Vec3i> cells, uint8_t color);
// Colors repeat when there are fewer than cells. Color 0 leaves a cell alone.
VoxelModel attach(const VoxelModel& model, std::span<const Vec3i> cells, std::span<const uint8_t> colors);
VoxelModel paint(const VoxelModel& model, std::span<const Vec3i> cells, std::span<const uint8_t> colors);
VoxelModel erase(const VoxelModel& model, std::span<const Vec3i> cells);
VoxelModel paint(const VoxelModel& model, std::span<const Vec3i> cells, uint8_t color);

// Color of a pattern that repeats in every direction.
uint8_t tiled_color(const VoxelModel& pattern, Vec3i cell);

}  // namespace vxl
