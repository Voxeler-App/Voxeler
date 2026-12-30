#pragma once

#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "errors.hpp"
#include "vec.hpp"

namespace vxl {

inline constexpr int kMaxModelSize = 256;

// Dense grid of palette indices. 0 is empty.
class VoxelModel {
public:
    explicit VoxelModel(Vec3i size) : size_(size) {
        for (int a = 0; a < 3; ++a) {
            if (size[a] < 1 || size[a] > kMaxModelSize) {
                throw InvalidArgument("model size out of range 1.." + std::to_string(kMaxModelSize) + ": " +
                                      std::to_string(size.x) + "x" + std::to_string(size.y) + "x" + std::to_string(size.z));
            }
        }
        cells_.resize(static_cast<size_t>(volume(size)));
    }

    Vec3i size() const { return size_; }
    bool contains(Vec3i p) const {
        return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
    }
    size_t offset(Vec3i p) const {
        return static_cast<size_t>(p.x) + static_cast<size_t>(size_.x) * (static_cast<size_t>(p.y) + static_cast<size_t>(size_.y) * static_cast<size_t>(p.z));
    }
    Box box() const { return {{}, size_}; }
    // The cells along x from p on.
    const uint8_t* row(Vec3i p) const { return cells_.data() + offset(p); }
    uint8_t* row(Vec3i p) { return cells_.data() + offset(p); }
    uint8_t at(Vec3i p) const { return cells_[offset(p)]; }
    uint8_t get(Vec3i p) const { return contains(p) ? at(p) : uint8_t{0}; }
    void set(Vec3i p, uint8_t color) { cells_[offset(p)] = color; }
    std::span<const uint8_t> cells() const { return cells_; }
    std::span<uint8_t> cells() { return cells_; }

    friend bool operator==(const VoxelModel&, const VoxelModel&) = default;

private:
    Vec3i size_;
    std::vector<uint8_t> cells_;
};

template <typename F>
void for_each_cell(Vec3i size, F&& f) {
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x) f(Vec3i{x, y, z});
}

// Calls f(p, color) for every cell that is not empty.
template <typename F>
void for_each_voxel(const VoxelModel& m, F&& f) {
    const Vec3i size = m.size();
    const uint8_t* row = m.cells().data();
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y, row += size.x)
            for (int x = 0; x < size.x;) {
                // Most cells are empty, so look at eight at a time.
                if (uint64_t eight = 0; x + 8 <= size.x) {
                    std::memcpy(&eight, row + x, 8);
                    if (eight == 0) {
                        x += 8;
                        continue;
                    }
                }
                const int end = std::min(x + 8, size.x);
                for (; x < end; ++x)
                    if (row[x]) f(Vec3i{x, y, z}, row[x]);
            }
}

}  // namespace vxl
