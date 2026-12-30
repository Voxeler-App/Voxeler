#pragma once

#include <optional>

#include "brush.hpp"

namespace vxl {

struct Bounds {
    Vec3i lo, hi;  // inclusive
};
struct Patch {
    Vec3i origin;
    VoxelModel voxels;
};

std::optional<Bounds> content_bounds(const VoxelModel& model);
VoxelModel transformed(const VoxelModel& model, const Rotation& rotation);
Rotation quarter_turn(int axis);
Rotation reflection(int axis);
// Turns up (+z) toward a face normal.
Rotation turn_from_up(Vec3i normal);
// Lays a drawing on a face so it reads upright from outside: x to the right, y up, z out of the face.
Rotation turn_onto_face(Vec3i normal);
VoxelModel shifted_wrapping(const VoxelModel& model, Vec3i delta);
VoxelModel resized(const VoxelModel& model, Vec3i size, Vec3i content_offset);
VoxelModel fitted(const VoxelModel& model);
VoxelModel hollowed(const VoxelModel& model);
VoxelModel upscaled(const VoxelModel& model, int factor);
// Nearest voxel, any size.
VoxelModel scaled(const VoxelModel& model, Vec3i size);
// Copies side by side along each axis.
VoxelModel repeated(const VoxelModel& model, Vec3i counts);
VoxelModel recolored(const VoxelModel& model, uint8_t from, uint8_t to);

std::optional<Patch> copy_cells(const VoxelModel& model, std::span<const Vec3i> cells);
VoxelModel pasted(const VoxelModel& model, const Patch& patch);
VoxelModel moved_cells(const VoxelModel& model, std::span<const Vec3i> cells, Vec3i delta);

}  // namespace vxl
