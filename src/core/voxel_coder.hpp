#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "voxel_model.hpp"

namespace vxl {

// How many blocks are packed together. More of them take less space, but only whole groups can be unpacked, each on one core.
inline constexpr size_t kGroupBlocks = 64;

// Compresses voxels without loss. Colors of cells next to each other are mostly the same.
std::vector<std::byte> packed(std::span<const PlacedBlock> blocks);
// Fills as many blocks as were packed. Throws when the bytes are not from there.
void unpack(std::span<const std::byte> bytes, std::span<Block* const> blocks);

}  // namespace vxl
