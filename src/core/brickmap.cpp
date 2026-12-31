#include "brickmap.hpp"

#include <algorithm>
#include <cstring>
#include <optional>

#include "parallel.hpp"

namespace vxl {
namespace {

constexpr int64_t kMaxIndexCells = int64_t{1} << 26;
constexpr uint32_t kMaxDistance = 64;

Vec3i bricks_for(Vec3i size) { return (size + Vec3i{kBrickSize - 1, kBrickSize - 1, kBrickSize - 1}) / kBrickSize; }

size_t index_offset(Vec3i bricks, Vec3i b) {
    return static_cast<size_t>(b.x) + static_cast<size_t>(bricks.x) * (static_cast<size_t>(b.y) + static_cast<size_t>(bricks.y) * static_cast<size_t>(b.z));
}
size_t brick_offset(Vec3i q) { return static_cast<size_t>(q.x + kBrickSize * (q.y + kBrickSize * q.z)); }

// Bricks are at most one further than their neighbors in the row beside, which starts one earlier.
void relax_row(uint8_t* row, const uint8_t* beside, int width) {
    for (int x = 0; x < width; ++x) row[x] = static_cast<uint8_t>(std::min<int>(row[x], std::min({beside[x], beside[x + 1], beside[x + 2]}) + 1));
}

// Exact Chebyshev distances: in the row, then in the plane, then in space.
void fill_distances(BrickMap& map) {
    const Vec3i n = map.bricks;
    const size_t row = static_cast<size_t>(n.x) + 2, plane = row * (static_cast<size_t>(n.y) + 2);
    // With a border, so that every brick has neighbors.
    std::vector<uint8_t> near(plane * (static_cast<size_t>(n.z) + 2), kMaxDistance);
    const auto border = [&](int y, int z) { return &near[plane * static_cast<size_t>(z + 1) + row * static_cast<size_t>(y + 1)]; };
    const auto for_planes = [&](const auto& f) {
        const int together = 1 + static_cast<int>((size_t{1} << 14) / plane);
        parallel_for((n.z + together - 1) / together, [&](int batch) {
            for (int z = batch * together; z < std::min(n.z, (batch + 1) * together); ++z) f(z);
        });
    };
    for_planes([&](int z) {
        for (int y = 0; y < n.y; ++y) {
            const uint32_t* entries = &map.index[index_offset(n, {0, y, z})];
            uint8_t* to = border(y, z) + 1;
            int away = kMaxDistance;
            for (int x = 0; x < n.x; ++x) to[x] = static_cast<uint8_t>(away = entries[x] & kBrickOccupied ? 0 : std::min<int>(away + 1, kMaxDistance));
            for (int x = n.x - 1; x >= 0; --x) to[x] = static_cast<uint8_t>(away = std::min<int>(away + 1, to[x]));
        }
        for (int y = 1; y < n.y; ++y) relax_row(border(y, z) + 1, border(y - 1, z), n.x);
        for (int y = n.y - 2; y >= 0; --y) relax_row(border(y, z) + 1, border(y + 1, z), n.x);
    });
    const auto cross = [&](int z, int from) {
        for (int y = 0; y < n.y; ++y)
            for (const int beside : {y - 1, y, y + 1}) relax_row(border(y, z) + 1, border(beside, from), n.x);
    };
    for (int z = 1; z < n.z; ++z) cross(z, z - 1);
    for (int z = n.z - 2; z >= 0; --z) cross(z, z + 1);
    for_planes([&](int z) {
        for (int y = 0; y < n.y; ++y) {
            uint32_t* entries = &map.index[index_offset(n, {0, y, z})];
            const uint8_t* from = border(y, z) + 1;
            for (int x = 0; x < n.x; ++x)
                if (from[x] != 0) entries[x] = from[x];
        }
    });
}

// Lets rays cross the empty 2 and 4 cell blocks of a brick in one step.
void mark_gaps(Brick& brick) {
    std::array<std::array<uint8_t, 4>, 4> pairs{};
    std::array<std::array<uint8_t, 2>, 2> halves{};
    size_t i = 0;
    for (size_t z = 0; z < 8; ++z)
        for (size_t y = 0; y < 8; ++y) {
            unsigned filled = 0;
            for (unsigned x = 0; x < 8; ++x) filled |= (brick[i++].color != 0 ? 1u : 0u) << x;
            const unsigned low = (filled | filled >> 1) & 0x55u;
            pairs[z / 2][y / 2] = static_cast<uint8_t>(pairs[z / 2][y / 2] | low | low << 1);
            halves[z / 4][y / 4] = static_cast<uint8_t>(halves[z / 4][y / 4] | (filled & 0x0Fu ? 0x0Fu : 0u) | (filled & 0xF0u ? 0xF0u : 0u));
        }
    i = 0;
    for (size_t z = 0; z < 8; ++z)
        for (size_t y = 0; y < 8; ++y)
            for (unsigned x = 0; x < 8; ++x, ++i)
                if (brick[i].color == 0) brick[i].mark = !(halves[z / 4][y / 4] >> x & 1u) ? 3 : (!(pairs[z / 2][y / 2] >> x & 1u) ? 1 : 0);
}

// Bricks are eighths of a block.
const uint8_t* brick_row(const Block& block, Vec3i brick, int y, int z) { return block.data() + cell_in_block(brick * kBrickSize + Vec3i{0, y, z}); }

const Block* block_with(const VoxelModel* model, Vec3i brick) { return model ? model->block(block_of(brick * kBrickSize)) : nullptr; }

template <typename F>
bool any_brick_row(const F& f) {
    for (int z = 0; z < kBrickSize; ++z)
        for (int y = 0; y < kBrickSize; ++y)
            if (f(y, z)) return true;
    return false;
}

bool differs(const VoxelModel* before, const VoxelModel* after, Vec3i brick) {
    const Block *a = block_with(before, brick), *b = block_with(after, brick);
    static constexpr std::array<uint8_t, kBrickSize> nothing{};
    return a != b && any_brick_row([&](int y, int z) { return std::memcmp(a ? brick_row(*a, brick, y, z) : nothing.data(), b ? brick_row(*b, brick, y, z) : nothing.data(), kBrickSize) != 0; });
}

Brick brick_of(const VoxelModel& model, const VoxelModel* marks, Vec3i brick) {
    Brick out{};
    const Block &block = *block_with(&model, brick), *marked = block_with(marks, brick);
    any_brick_row([&](int y, int z) {
        const uint8_t *colors = brick_row(block, brick, y, z), *chosen = marked ? brick_row(*marked, brick, y, z) : nullptr;
        const size_t to = brick_offset({0, y, z});
        for (size_t x = 0; x < kBrickSize; ++x)
            if (colors[x]) out[to + x] = {colors[x], static_cast<uint8_t>(chosen && chosen[x] ? 1 : 0)};
        return false;
    });
    mark_gaps(out);
    return out;
}

bool is_empty(const VoxelModel* model, Vec3i brick) {
    const Block* block = block_with(model, brick);
    static constexpr std::array<uint8_t, kBrickSize> nothing{};
    return !block || !any_brick_row([&](int y, int z) { return std::memcmp(brick_row(*block, brick, y, z), nothing.data(), kBrickSize) != 0; });
}

// Full passes over the index take too long for every stroke on a larger one.
constexpr int64_t kSmallIndex = int64_t{1} << 16;

// Corrects the distances around bricks that were just filled. Returns where entries changed.
Box bring_closer(BrickMap& map, std::vector<Vec3i> open) {
    Box changed = box_between(open.front(), open.front());
    const Box all{{}, map.bricks};
    for (size_t next = 0; next < open.size(); ++next) {
        const Vec3i from = open[next];
        changed = joined(changed, box_between(from, from));
        const uint32_t entry = map.index[index_offset(map.bricks, from)], further = (entry & kBrickOccupied ? 0u : entry) + 1u;
        const Box around = overlap({from - Vec3i{1, 1, 1}, from + Vec3i{2, 2, 2}}, all);
        for_each_cell(around.size(), [&](Vec3i q) {
            uint32_t& other = map.index[index_offset(map.bricks, around.lo + q)];
            if (other & kBrickOccupied || other <= further) return;
            other = further;
            open.push_back(around.lo + q);
        });
    }
    return changed;
}

}  // namespace

Vec3i atlas_cell(uint32_t brick) {
    const int id = static_cast<int>(brick), column = id / kAtlasDepth;
    return Vec3i{column % kAtlasRow, column / kAtlasRow, id % kAtlasDepth} * kBrickSize;
}

Vec3i atlas_size(size_t bricks) {
    const int count = std::max(1, static_cast<int>(bricks)), columns = (count + kAtlasDepth - 1) / kAtlasDepth;
    return Vec3i{std::min(columns, kAtlasRow), (columns + kAtlasRow - 1) / kAtlasRow, columns > 1 ? kAtlasDepth : count} * kBrickSize;
}

ModelBricks::Change ModelBricks::show(ModelPtr model, ModelPtr marks) {
    if (!model) marks = nullptr;
    if (marks && marks->size() != model->size()) throw InvalidArgument("highlight marks do not match the model");
    const Vec3i bricks = model ? bricks_for(model->size()) : Vec3i{1, 1, 1};
    Change change;
    const bool starts_over = !model || !model_ || model->size() != model_->size();
    if (starts_over) {
        map_ = {{}, bricks, std::vector<uint32_t>(static_cast<size_t>(volume(bricks)), kMaxDistance), {}};
        unused_.clear();
        model_ = marks_ = nullptr;
        change.index = Box{{}, bricks};
    }

    std::vector<Vec3i> changed = changed_blocks(model_.get(), model.get());
    const auto same_block = [&](Vec3i block) { return (model_ ? model_->block(block) : nullptr) == (model ? model->block(block) : nullptr); };
    for (const Vec3i block : changed_blocks(marks_.get(), marks.get()))
        if (same_block(block)) changed.push_back(block);

    enum class Fate : uint8_t { Same, Emptied, Filled };
    std::vector<std::array<Fate, 8>> fates(changed.size());
    const auto brick_in = [&](Vec3i block, size_t i) { return block * 2 + Vec3i{static_cast<int>(i & 1), static_cast<int>(i >> 1 & 1), static_cast<int>(i >> 2)}; };
    parallel_for(static_cast<int>(changed.size() + 63) / 64, [&](int batch) {
        const size_t first = static_cast<size_t>(batch) * 64;
        for (size_t c = first; c < std::min(first + 64, changed.size()); ++c)
            for (size_t i = 0; i < 8; ++i) {
                const Vec3i b = brick_in(changed[c], i);
                if (b.x < bricks.x && b.y < bricks.y && b.z < bricks.z && (differs(model_.get(), model.get(), b) || differs(marks_.get(), marks.get(), b)))
                    fates[c][i] = is_empty(model.get(), b) ? Fate::Emptied : Fate::Filled;
            }
    });
    struct Update {
        Vec3i brick;
        uint32_t id;
    };
    std::vector<Update> updates;
    std::vector<Vec3i> added;
    std::optional<Box> touched;
    for (size_t c = 0; c < changed.size(); ++c)
        for (size_t i = 0; i < 8; ++i) {
            const Fate fate = fates[c][i];
            if (fate == Fate::Same) continue;
            const Vec3i b = brick_in(changed[c], i);
            uint32_t& entry = map_.index[index_offset(bricks, b)];
            const bool was_filled = entry & kBrickOccupied;
            if (fate == Fate::Emptied) {
                if (!was_filled) continue;
                unused_.push_back(entry & ~kBrickOccupied);
                // Never too far, which is all that rays need.
                entry = 1;
                touched = joined(touched, box_between(b, b));
                continue;
            }
            if (!was_filled) {
                if (unused_.empty()) {
                    if (map_.atlas.size() == kMaxBricks) {
                        *this = {};
                        throw InvalidArgument("the object has too many voxels to display");
                    }
                    unused_.push_back(static_cast<uint32_t>(map_.atlas.size()));
                    map_.atlas.emplace_back();
                }
                entry = kBrickOccupied | unused_.back();
                unused_.pop_back();
                added.push_back(b);
                touched = joined(touched, box_between(b, b));
            }
            updates.push_back({b, entry & ~kBrickOccupied});
        }
    parallel_for(static_cast<int>(updates.size() + 63) / 64, [&](int batch) {
        const size_t first = static_cast<size_t>(batch) * 64;
        for (size_t i = first; i < std::min(first + 64, updates.size()); ++i) map_.atlas[updates[i].id] = brick_of(*model, marks.get(), updates[i].brick);
    });
    if (touched) {
        if (starts_over || volume(bricks) <= kSmallIndex) {
            fill_distances(map_);
            touched = Box{{}, bricks};
        } else if (!added.empty()) {
            touched = joined(touched, bring_closer(map_, std::move(added)));
        }
        change.index = touched;
    }
    for (const Update& u : updates) change.bricks.push_back(u.id);
    std::sort(change.bricks.begin(), change.bricks.end());
    model_ = std::move(model);
    marks_ = std::move(marks);
    return change;
}

BrickMap brickmap_of_model(const VoxelModel& model) {
    ModelBricks bricks;
    bricks.show(std::make_shared<VoxelModel>(model), nullptr);
    return bricks.map();
}

BrickMap brickmap_of_instances(const Document& doc, std::span<const Instance> instances) {
    std::optional<Box> all;
    for (const Instance& i : instances) {
        if (!i.visible) continue;
        all = joined(all, instance_bounds(doc, i));
    }
    if (!all) return {{}, {1, 1, 1}, {1}, {}};
    const Vec3i size = all->size();
    if (std::max({size.x, size.y, size.z}) > kMaxBrickSide * kBrickSize) throw InvalidArgument("the objects are too far apart to display");
    const Vec3i bricks = bricks_for(size);
    if (volume(bricks) > kMaxIndexCells) throw InvalidArgument("scene is too large to display");
    BrickMap map{all->lo, bricks, std::vector<uint32_t>(static_cast<size_t>(volume(bricks))), {}};
    for (const Instance& i : instances) {
        if (!i.visible) continue;
        const VoxelModel& model = *doc.models[static_cast<size_t>(i.model)];
        const Vec3i first = world_cell(i, model.size(), {}) - map.origin;
        const std::array<Vec3i, 3> steps{i.transform.rotation * unit_axis(0), i.transform.rotation * unit_axis(1), i.transform.rotation * unit_axis(2)};
        for_each_voxel(model, [&](Vec3i p, uint8_t c) {
            const Vec3i cell = first + steps[0] * p.x + steps[1] * p.y + steps[2] * p.z, b{cell.x >> 3, cell.y >> 3, cell.z >> 3};
            uint32_t& entry = map.index[index_offset(bricks, b)];
            if (entry == 0) {
                if (map.atlas.size() == kMaxBricks) throw InvalidArgument("scene has too many voxels to display");
                entry = kBrickOccupied | static_cast<uint32_t>(map.atlas.size());
                map.atlas.emplace_back();
            }
            map.atlas[entry & ~kBrickOccupied][brick_offset({cell.x & 7, cell.y & 7, cell.z & 7})].color = c;
        });
    }
    parallel_for(static_cast<int>(map.atlas.size() + 255) / 256, [&](int batch) {
        const size_t first = static_cast<size_t>(batch) * 256;
        for (size_t i = first; i < std::min(first + 256, map.atlas.size()); ++i) mark_gaps(map.atlas[i]);
    });
    fill_distances(map);
    return map;
}

Texel texel_at(const BrickMap& map, Vec3i p) {
    const Vec3i b = p / kBrickSize;
    const uint32_t entry = map.index[index_offset(map.bricks, b)];
    return entry & kBrickOccupied ? map.atlas[entry & ~kBrickOccupied][brick_offset(p - b * kBrickSize)] : Texel{};
}

uint8_t color_at(const BrickMap& map, Vec3i p) {
    const Vec3i size = map.bricks * kBrickSize;
    const bool outside = p.x < 0 || p.y < 0 || p.z < 0 || p.x >= size.x || p.y >= size.y || p.z >= size.z;
    return outside ? uint8_t{0} : texel_at(map, p).color;
}

}  // namespace vxl
