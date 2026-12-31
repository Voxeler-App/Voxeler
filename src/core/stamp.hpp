#pragma once

#include <array>
#include <cstdint>

#include "format/voxel_model.hpp"

namespace vxl {

inline constexpr int kMaxStampSize = 32;

// A black and white drawing, row by row from the top. Only the first `size` rows and columns count,
// so shrinking and growing again loses nothing.
struct FlatStamp {
    int size = 8;
    int depth = 1;  // layers it adds
    std::array<uint8_t, static_cast<size_t>(kMaxStampSize) * kMaxStampSize> cells{};

    static constexpr size_t index(int column, int row) { return static_cast<size_t>(row) * kMaxStampSize + static_cast<size_t>(column); }
    bool contains(int column, int row) const { return column >= 0 && row >= 0 && column < size && row < size; }
    friend bool operator==(const FlatStamp&, const FlatStamp&) = default;
};

FlatStamp starter_stamp();
FlatStamp inverted(const FlatStamp& stamp);
FlatStamp turned_clockwise(const FlatStamp& stamp);
// Lies flat: columns along x, rows down along -y, depth along z.
VoxelModel stamp_model(const FlatStamp& stamp, uint8_t color);

}  // namespace vxl
