#pragma once

#include <optional>

#include "format/voxel_model.hpp"

namespace vxl {

struct Ray {
    Vec3f origin;
    Vec3f direction;
};
struct VoxelHit {
    Vec3i cell;
    Vec3i normal;
    float distance = 0.0f;
};

// Nothing for a ray that starts in a voxel, as it does not come from any side.
std::optional<VoxelHit> raycast(const VoxelModel& model, const Ray& ray);
// First cell inside the box touching the far walls, with the wall's inward normal.
std::optional<VoxelHit> raycast_far_wall(Vec3i size, const Ray& ray);
// The same cell for a ray through the box. One that passes by gets the closest at the edge of those walls.
Vec3i nearest_on_far_wall(Vec3i size, const Ray& ray);

// Signed distance from `anchor` along a unit axis to where the ray passes closest.
float distance_along_axis(Vec3f anchor, Vec3f axis, const Ray& ray);

}  // namespace vxl
