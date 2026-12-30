#pragma once

#include <cstddef>
#include <vector>

#include "colors.hpp"
#include "mesh.hpp"

namespace vxl {

// Binary glTF 2.0, y-up, one material per used palette entry.
std::vector<std::byte> glb_bytes(const std::vector<Quad>& quads, const Palette& palette, const std::array<Dict, 256>& materials);
// Horizontal layers from bottom to top, stacked downward in one image. For sprite stacking.
Image layer_strip(const VoxelModel& model, const Palette& palette);

}  // namespace vxl
