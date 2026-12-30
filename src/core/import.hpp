#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "colors.hpp"

namespace vxl {

struct ColoredVoxel {
    Vec3i cell;
    Rgba color;
};

std::vector<ColoredVoxel> read_qubicle(std::span<const std::byte> bytes);
// Point clouds: "x y z [r g b]" lines, or PLY (ascii and binary little-endian).
// `longest_side` scales the cloud to that many voxels. 0 keeps its coordinates.
std::vector<ColoredVoxel> read_xyz(const std::string& text, int longest_side);
std::vector<ColoredVoxel> read_ply(std::span<const std::byte> bytes, int longest_side);
// Bright pixels become high columns. Colors come from `colors` when it has the same size, else from the heights.
std::vector<ColoredVoxel> voxels_from_heights(const Image& heights, const Image& colors, int max_height);
// One voxel per opaque pixel, standing upright.
std::vector<ColoredVoxel> voxels_from_picture(const Image& picture);

// Picks a palette and splits anything larger than a model into tiles. Rests on the ground, centered.
Document document_from_voxels(std::span<const ColoredVoxel> voxels);
// Adds another scene as one group. Colors are matched, then given free palette entries, then approximated.
Document with_scene(const Document& doc, const Document& other, const std::string& name);

}  // namespace vxl
