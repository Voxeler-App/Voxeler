#pragma once

#include <array>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "errors.hpp"
#include "vec.hpp"

namespace vxl {

inline constexpr int kMaxModelSize = 16384;
// What the renderer can walk through, empty or not: 4096 x 4096 x 2048, or as much in another shape.
inline constexpr int64_t kMaxModelSpace = int64_t{1} << 35;

// How long one side may become while the others stay.
constexpr int longest_side(Vec3i size, int axis) { return static_cast<int>(std::min(int64_t{kMaxModelSize}, kMaxModelSpace / (volume(size) / size[axis]))); }

inline constexpr int kBlockSize = 16;
inline constexpr size_t kMaxBlocks = size_t{1} << 17;  // 512 MB
// Cells along x, then y, then z.
using Block = std::array<uint8_t, size_t{kBlockSize} * kBlockSize * kBlockSize>;

constexpr Vec3i block_of(Vec3i cell) { return {cell.x >> 4, cell.y >> 4, cell.z >> 4}; }
constexpr size_t cell_in_block(Vec3i cell) { return static_cast<size_t>((cell.x & 15) | (cell.y & 15) << 4 | (cell.z & 15) << 8); }
constexpr Box block_box(Vec3i block) { return {block * kBlockSize, (block + Vec3i{1, 1, 1}) * kBlockSize}; }

// Grid of palette indices. 0 is empty. Only blocks with something in them take memory, and copies share all blocks until one is changed.
class VoxelModel {
public:
    explicit VoxelModel(Vec3i size);

    Vec3i size() const { return size_; }
    Box box() const { return {{}, size_}; }
    // Blocks along each axis. The last ones may reach past the end, and are always empty there.
    Vec3i blocks() const { return (size_ + Vec3i{kBlockSize - 1, kBlockSize - 1, kBlockSize - 1}) / kBlockSize; }
    bool contains(Vec3i p) const {
        return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
    }
    uint8_t at(Vec3i p) const {
        const Block* b = block(block_of(p));
        return b ? (*b)[cell_in_block(p)] : uint8_t{0};
    }
    uint8_t get(Vec3i p) const { return contains(p) ? at(p) : uint8_t{0}; }
    void set(Vec3i p, uint8_t color) {
        if (at(p) != color) edit_block(block_of(p))[cell_in_block(p)] = color;
    }

    // Null when nothing is in it.
    const Block* block(Vec3i b) const {
        const Chunk* chunk = chunks_[chunk_index(b)].get();
        return chunk ? (*chunk)[slot(b)].get() : nullptr;
    }
    // To write to. Not for several threads at once, but what it returns stays valid until the model is copied.
    Block& edit_block(Vec3i b);
    // Takes over a block of another model without copying it. It must be empty past the end of this one.
    void share_block(Vec3i b, const VoxelModel& from, Vec3i source);
    // To call after taking cells out of a block. Frees it when none are left.
    void drop_if_empty(Vec3i b);

    size_t bytes() const;
    // Leaves out what the other one has in the same place.
    size_t bytes_beside(const VoxelModel& other) const;

    friend bool operator==(const VoxelModel& a, const VoxelModel& b);

private:
    static constexpr int kChunkSize = 8;  // blocks
    using Chunk = std::array<std::shared_ptr<Block>, size_t{kChunkSize} * kChunkSize * kChunkSize>;

    size_t chunk_index(Vec3i b) const {
        return static_cast<size_t>(b.x >> 3) + static_cast<size_t>(table_.x) * (static_cast<size_t>(b.y >> 3) + static_cast<size_t>(table_.y) * static_cast<size_t>(b.z >> 3));
    }
    static size_t slot(Vec3i b) { return static_cast<size_t>((b.x & 7) | (b.y & 7) << 3 | (b.z & 7) << 6); }
    std::shared_ptr<Block>& place_of(Vec3i b);

    Vec3i size_, table_;
    std::vector<std::shared_ptr<Chunk>> chunks_;
    size_t filled_ = 0;

    friend struct BlockWalk;
};

struct PlacedBlock {
    Vec3i at;
    const Block* cells;
};
// Those with something in them, along x, then y, then z.
std::vector<PlacedBlock> blocks_of(const VoxelModel& model);
// The same, for some layers.
std::vector<PlacedBlock> blocks_of(const VoxelModel& model, int low_z, int high_z);

// Writes many cells near each other without looking up their block each time. The model must not be copied meanwhile.
class CellWriter {
public:
    explicit CellWriter(VoxelModel& model) : model_(model) {}
    void set(Vec3i p, uint8_t color) {
        const Vec3i b = block_of(p);
        if (!cells_ || b != at_) cells_ = &model_.edit_block(b), at_ = b;
        (*cells_)[cell_in_block(p)] = color;
    }

private:
    VoxelModel& model_;
    Vec3i at_;
    Block* cells_ = nullptr;
};

template <typename F>
void for_each_cell(Vec3i size, F&& f) {
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x) f(Vec3i{x, y, z});
}

// Calls f(offset in the block, color) for the cells of a row that are not empty.
template <typename F>
void for_each_in_row(const uint8_t* row, F&& f) {
    for (int half = 0; half < kBlockSize; half += 8) {
        uint64_t eight = 0;
        std::memcpy(&eight, row + half, 8);
        if (eight == 0) continue;
        for (int x = half; x < half + 8; ++x)
            if (row[x]) f(x, row[x]);
    }
}

// Calls f(p, color) for every cell that is not empty, along x, then y, then z.
template <typename F>
void for_each_voxel(const VoxelModel& m, F&& f) {
    for (int layer = 0; layer < m.blocks().z; ++layer) {
        const std::vector<PlacedBlock> blocks = blocks_of(m, layer, layer + 1);
        for (int z = 0; z < kBlockSize; ++z)
            for (size_t first = 0, last = 0; first < blocks.size(); first = last) {
                while (last < blocks.size() && blocks[last].at.y == blocks[first].at.y) ++last;
                for (int y = 0; y < kBlockSize; ++y)
                    for (size_t i = first; i < last; ++i) {
                        const Vec3i start = blocks[i].at * kBlockSize + Vec3i{0, y, z};
                        for_each_in_row(blocks[i].cells->data() + cell_in_block(start), [&](int x, uint8_t color) { f(start + Vec3i{x, 0, 0}, color); });
                    }
            }
    }
}

// Those that are not the same block in both, which are of one size. Null has no blocks at all.
std::vector<Vec3i> changed_blocks(const VoxelModel* before, const VoxelModel* after);

// The cells of a box, in one piece. Those outside of the model are empty.
std::vector<uint8_t> dense_cells(const VoxelModel& model, const Box& box);

}  // namespace vxl
