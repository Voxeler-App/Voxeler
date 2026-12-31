#pragma once

#include "core/brickmap.hpp"
#include "core/brush.hpp"

namespace vxl {

inline int count(const VoxelModel& m) {
    int n = 0;
    for_each_voxel(m, [&](Vec3i, uint8_t) { ++n; });
    return n;
}

inline VoxelModel with_boxes(const VoxelModel& m, Boxes boxes, uint8_t color) { return attach(m, std::array{colored(std::move(boxes), color)}); }
// Both corners included.
inline VoxelModel with_box(const VoxelModel& m, Vec3i a, Vec3i b, uint8_t color) { return with_boxes(m, {box_between(a, b)}, color); }
inline VoxelModel with_ball(const VoxelModel& m, Vec3i center, int diameter, uint8_t color) {
    Boxes boxes = ball_boxes(diameter);
    for (Box& b : boxes) b = moved(b, center);
    return with_boxes(m, std::move(boxes), color);
}
inline VoxelModel solid(Vec3i size, uint8_t color) { return with_box(VoxelModel(size), {}, size - Vec3i{1, 1, 1}, color); }

inline VoxelModel marks_on(Vec3i size, const std::vector<Vec3i>& cells) {
    VoxelModel out(size);
    for (const Vec3i c : cells) out.set(c, 1);
    return out;
}
inline std::vector<Vec3i> cells_of(const VoxelModel& marks) {
    std::vector<Vec3i> out;
    for_each_voxel(marks, [&](Vec3i p, uint8_t) { out.push_back(p); });
    return out;
}
inline BrickMap brickmap_of_model(const VoxelModel& m) {
    ModelBricks bricks;
    bricks.show(std::make_shared<VoxelModel>(m), nullptr);
    return bricks.map();
}
inline int64_t cells_in(const Boxes& boxes) {
    int64_t n = 0;
    for (const Box& b : boxes) n += volume(b.size());
    return n;
}

}  // namespace vxl
