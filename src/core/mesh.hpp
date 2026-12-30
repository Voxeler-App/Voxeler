#pragma once

#include <string>
#include <vector>

#include "document.hpp"

namespace vxl {

// Axis-aligned rectangle of same-colored faces. Corners are counter-clockwise seen from outside.
struct Quad {
    std::array<Vec3i, 4> corners;
    Vec3i normal;
    uint8_t color = 0;
};

std::vector<Quad> greedy_mesh(const VoxelModel& model);
std::vector<Quad> scene_mesh(const Document& doc, int frame);

// Z-up voxel space becomes Y-up. Colors come from a 256x1 palette image referenced by the material.
std::string obj_text(const std::vector<Quad>& quads, const std::string& material_file);
std::string mtl_text(const std::string& palette_image);
std::string ply_text(const std::vector<Quad>& quads, const Palette& palette);

}  // namespace vxl
