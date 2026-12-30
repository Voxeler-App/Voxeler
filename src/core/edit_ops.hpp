#pragma once

#include <optional>

#include "voxel_model.hpp"

namespace vxl {

// Voxels lifted out of a model.
struct Patch {
    Vec3i origin;
    VoxelModel voxels;
};

std::optional<Box> content_bounds(const VoxelModel& model);
// Turns about the center.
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
// Nearest voxel, any size.
VoxelModel scaled(const VoxelModel& model, Vec3i size);
// Copies side by side along each axis.
VoxelModel repeated(const VoxelModel& model, Vec3i counts);
VoxelModel recolored(const VoxelModel& model, uint8_t from, uint8_t to);

// Marks are a model of the same size, with 1 where a cell is meant.
std::optional<Patch> lifted(const VoxelModel& model, const VoxelModel& marks);
VoxelModel without_marked(const VoxelModel& model, const VoxelModel& marks);
VoxelModel painted(const VoxelModel& model, const VoxelModel& marks, uint8_t color);
VoxelModel pasted(const VoxelModel& model, const Patch& patch);
// Where the patch would land.
VoxelModel marks_under(const Patch& patch, Vec3i model_size);

}  // namespace vxl
