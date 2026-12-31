#pragma once

#include "edit_ops.hpp"

// Moves or softens the edge of an object or of a selection. Distances are round, so corners become round too.
namespace vxl {

inline constexpr int kMaxReach = 16;

// New voxels have the color of the nearest old one. The space grows where it is too small, up to the largest model. The origin is where its
// first cell was before.
Patch dilated(const VoxelModel& model, int reach);
// What lies outside the space counts as empty.
VoxelModel eroded(const VoxelModel& model, int reach);
// Removes voxels at random, the more the closer they are to the surface.
VoxelModel feathered(const VoxelModel& model, int reach);

// The edge of a selection is where voxels are not selected. Empty space does not count, or the visible surface would always go first.
VoxelModel dilated_marks(const VoxelModel& model, const VoxelModel& marks, int reach);
VoxelModel eroded_marks(const VoxelModel& model, const VoxelModel& marks, int reach);
VoxelModel feathered_marks(const VoxelModel& model, const VoxelModel& marks, int reach);

}  // namespace vxl
