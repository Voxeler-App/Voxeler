#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "colors.hpp"

namespace vxl {

inline constexpr size_t kMaxVoxels = size_t{1} << 25;  // of one import, 512 MB

struct ColoredVoxel {
    Vec3i cell;
    Rgba color;
};

std::vector<ColoredVoxel> read_qubicle(std::span<const std::byte> bytes);
// Point clouds: "x y z [r g b]" lines, or PLY (ascii and binary little-endian).
// `longest_side` scales the cloud to that many voxels. 0 keeps its coordinates.
std::vector<ColoredVoxel> read_xyz(const std::string& text, int longest_side, bool y_is_up);
std::vector<ColoredVoxel> read_ply(std::span<const std::byte> bytes, int longest_side, bool y_is_up);
// Bright pixels become high columns.
std::vector<ColoredVoxel> voxels_from_heights(const Image& heights, int max_height);
// One voxel per opaque pixel, standing upright.
std::vector<ColoredVoxel> voxels_from_picture(const Image& picture);

// One object with a palette of its own. Rests on the ground, centered.
Document document_from_voxels(std::span<const ColoredVoxel> voxels);

}  // namespace vxl
