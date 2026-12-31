#include "voxel_model.hpp"

#include <atomic>

namespace vxl {
namespace {

constexpr Block kNothing{};

bool same_cells(const Block* a, const Block* b) { return a == b || std::memcmp(a ? a : &kNothing, b ? b : &kNothing, sizeof(Block)) == 0; }

std::string text_of(Vec3i size) { return std::to_string(size.x) + "x" + std::to_string(size.y) + "x" + std::to_string(size.z); }

}  // namespace

VoxelModel::VoxelModel(Vec3i size) : size_(size) {
    if (std::min({size.x, size.y, size.z}) < 1 || std::max({size.x, size.y, size.z}) > kMaxModelSize)
        throw InvalidArgument("model size out of range 1.." + std::to_string(kMaxModelSize) + ": " + text_of(size));
    if (volume(size) > kMaxModelSpace) throw InvalidArgument("an object cannot span " + text_of(size));
    table_ = (blocks() + Vec3i{kChunkSize - 1, kChunkSize - 1, kChunkSize - 1}) / kChunkSize;
    chunks_.resize(static_cast<size_t>(volume(table_)));
}

namespace {

template <typename T>
bool is_shared(const std::shared_ptr<T>& p) {
    if (p.use_count() > 1) return true;
    // Another thread may just have let go of it, after reading.
    std::atomic_thread_fence(std::memory_order_acquire);
    return false;
}

}  // namespace

std::shared_ptr<Block>& VoxelModel::place_of(Vec3i b) {
    std::shared_ptr<Chunk>& chunk = chunks_[chunk_index(b)];
    if (!chunk) chunk = std::make_shared<Chunk>();
    else if (is_shared(chunk)) chunk = std::make_shared<Chunk>(*chunk);
    return (*chunk)[slot(b)];
}

Block& VoxelModel::edit_block(Vec3i b) {
    std::shared_ptr<Block>& place = place_of(b);
    if (!place) {
        if (filled_ == kMaxBlocks) throw InvalidArgument("the object would have too many voxels");
        place = std::make_shared<Block>();
        ++filled_;
    } else if (is_shared(place)) {
        place = std::make_shared<Block>(*place);
    }
    return *place;
}

void VoxelModel::share_block(Vec3i b, const VoxelModel& from, Vec3i source) {
    const std::shared_ptr<Chunk>& chunk = from.chunks_[from.chunk_index(source)];
    const std::shared_ptr<Block> shared = chunk ? (*chunk)[slot(source)] : nullptr;
    std::shared_ptr<Block>& place = place_of(b);
    if (shared && !place && filled_ == kMaxBlocks) throw InvalidArgument("the object would have too many voxels");
    filled_ = filled_ + (shared ? 1 : 0) - (place ? 1 : 0);
    place = shared;
}

void VoxelModel::drop_if_empty(Vec3i b) {
    if (!block(b) || !same_cells(block(b), nullptr)) return;
    place_of(b) = nullptr;
    --filled_;
    std::shared_ptr<Chunk>& chunk = chunks_[chunk_index(b)];
    if (std::all_of(chunk->begin(), chunk->end(), [](const std::shared_ptr<Block>& left) { return !left; })) chunk = nullptr;
}

size_t VoxelModel::bytes() const {
    const auto missing = std::count(chunks_.begin(), chunks_.end(), nullptr);
    return filled_ * sizeof(Block) + (chunks_.size() - static_cast<size_t>(missing)) * sizeof(Chunk) + chunks_.size() * sizeof(chunks_[0]);
}

size_t VoxelModel::bytes_beside(const VoxelModel& other) const {
    if (other.size_ != size_) return bytes();
    size_t own = chunks_.size() * sizeof(chunks_[0]);
    for (size_t c = 0; c < chunks_.size(); ++c) {
        if (!chunks_[c] || chunks_[c] == other.chunks_[c]) continue;
        own += sizeof(Chunk);
        for (size_t i = 0; i < chunks_[c]->size(); ++i) {
            const std::shared_ptr<Block>& block = (*chunks_[c])[i];
            if (block && !(other.chunks_[c] && (*other.chunks_[c])[i] == block)) own += sizeof(Block);
        }
    }
    return own;
}

bool operator==(const VoxelModel& a, const VoxelModel& b) {
    if (a.size_ != b.size_) return false;
    static const VoxelModel::Chunk none{};
    for (size_t c = 0; c < a.chunks_.size(); ++c) {
        if (a.chunks_[c] == b.chunks_[c]) continue;
        const VoxelModel::Chunk &left = a.chunks_[c] ? *a.chunks_[c] : none, &right = b.chunks_[c] ? *b.chunks_[c] : none;
        for (size_t i = 0; i < left.size(); ++i)
            if (!same_cells(left[i].get(), right[i].get())) return false;
    }
    return true;
}

// Knows how a model keeps its blocks, so that it can pass over many missing ones at once.
struct BlockWalk {
    static std::vector<PlacedBlock> run(const VoxelModel& m, int low_z, int high_z) {
        constexpr int kChunk = VoxelModel::kChunkSize;
        std::vector<PlacedBlock> out;
        const Vec3i blocks = m.blocks();
        std::vector<std::pair<int, const VoxelModel::Chunk*>> row;
        for (int z = low_z; z < high_z; ++z)
            for (int y = 0; y < blocks.y; ++y) {
                if (y % kChunk == 0) {
                    row.clear();
                    for (int x = 0; x < m.table_.x; ++x)
                        if (const VoxelModel::Chunk* chunk = m.chunks_[m.chunk_index({x * kChunk, y, z})].get()) row.push_back({x * kChunk, chunk});
                }
                for (const auto& [first, chunk] : row)
                    for (int x = first; x < first + kChunk; ++x)
                        if (const Block* b = (*chunk)[VoxelModel::slot({x, y, z})].get()) out.push_back({{x, y, z}, b});
            }
        return out;
    }

    static std::vector<Vec3i> differences(const VoxelModel& before, const VoxelModel& after) {
        constexpr int kChunk = VoxelModel::kChunkSize;
        std::vector<Vec3i> out;
        for_each_cell(after.table_, [&](Vec3i c) {
            const size_t at = after.chunk_index(c * kChunk);
            const VoxelModel::Chunk *a = before.chunks_[at].get(), *b = after.chunks_[at].get();
            if (a == b) return;
            for_each_cell({kChunk, kChunk, kChunk}, [&](Vec3i q) {
                const size_t i = VoxelModel::slot(q);
                if ((a ? (*a)[i].get() : nullptr) != (b ? (*b)[i].get() : nullptr)) out.push_back(c * kChunk + q);
            });
        });
        return out;
    }
};

std::vector<PlacedBlock> blocks_of(const VoxelModel& model, int low_z, int high_z) { return BlockWalk::run(model, low_z, high_z); }
std::vector<PlacedBlock> blocks_of(const VoxelModel& model) { return blocks_of(model, 0, model.blocks().z); }

std::vector<Vec3i> changed_blocks(const VoxelModel* before, const VoxelModel* after) {
    if (before && after) return BlockWalk::differences(*before, *after);
    std::vector<Vec3i> out;
    if (const VoxelModel* either = before ? before : after)
        for (const PlacedBlock& b : blocks_of(*either)) out.push_back(b.at);
    return out;
}

std::vector<uint8_t> dense_cells(const VoxelModel& model, const Box& box) {
    const Vec3i size = box.size();
    std::vector<uint8_t> out(static_cast<size_t>(volume(size)));
    const Box inside = overlap(box, model.box());
    if (std::min({inside.size().x, inside.size().y, inside.size().z}) <= 0) return out;
    const Vec3i low = block_of(inside.lo), high = block_of(inside.hi - Vec3i{1, 1, 1});
    for (int bz = low.z; bz <= high.z; ++bz)
        for (int by = low.y; by <= high.y; ++by)
            for (int bx = low.x; bx <= high.x; ++bx) {
                const Block* block = model.block({bx, by, bz});
                if (!block) continue;
                const Box part = overlap(block_box({bx, by, bz}), inside);
                for (int z = part.lo.z; z < part.hi.z; ++z)
                    for (int y = part.lo.y; y < part.hi.y; ++y) {
                        const Vec3i to = Vec3i{part.lo.x, y, z} - box.lo;
                        const size_t at = static_cast<size_t>(to.x) + static_cast<size_t>(size.x) * (static_cast<size_t>(to.y) + static_cast<size_t>(size.y) * static_cast<size_t>(to.z));
                        std::copy_n(block->data() + cell_in_block({part.lo.x, y, z}), part.size().x, &out[at]);
                    }
            }
    return out;
}

}  // namespace vxl
