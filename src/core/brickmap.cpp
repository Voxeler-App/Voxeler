#include "brickmap.hpp"

#include <algorithm>
#include <cstring>
#include <optional>

#include "parallel.hpp"

namespace vxl {
namespace {

constexpr int64_t kMaxIndexCells = int64_t{1} << 26;
constexpr size_t kMaxBricks = size_t{1} << 19;
constexpr uint32_t kMaxDistance = 64;

Vec3i bricks_for(Vec3i size) { return (size + Vec3i{kBrickSize - 1, kBrickSize - 1, kBrickSize - 1}) / kBrickSize; }

size_t index_offset(Vec3i bricks, Vec3i b) {
    return static_cast<size_t>(b.x) + static_cast<size_t>(bricks.x) * (static_cast<size_t>(b.y) + static_cast<size_t>(bricks.y) * static_cast<size_t>(b.z));
}
size_t brick_offset(Vec3i q) { return static_cast<size_t>(q.x + kBrickSize * (q.y + kBrickSize * q.z)); }

// Two raster passes over the 26-neighborhood give exact Chebyshev distances.
void fill_distances(BrickMap& map) {
    const Vec3i n = map.bricks;
    for (uint32_t& e : map.index)
        if (!(e & kBrickOccupied)) e = kMaxDistance;
    const auto relax = [&](Vec3i p, int direction) {
        uint32_t& entry = map.index[index_offset(n, p)];
        if (entry & kBrickOccupied) return;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if ((dz * 9 + dy * 3 + dx) * direction >= 0) continue;
                    const Vec3i q = p + Vec3i{dx, dy, dz};
                    if (q.x < 0 || q.y < 0 || q.z < 0 || q.x >= n.x || q.y >= n.y || q.z >= n.z) continue;
                    const uint32_t other = map.index[index_offset(n, q)];
                    entry = std::min(entry, (other & kBrickOccupied ? 0u : other) + 1u);
                }
    };
    for_each_cell(n, [&](Vec3i p) { relax(p, 1); });
    for_each_cell(n, [&](Vec3i p) { relax(n - Vec3i{1, 1, 1} - p, -1); });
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

// Calls f(row start in the model, row start in the brick, cells) for the part of a brick inside the model. Stops when f returns true.
template <typename F>
bool any_row(const VoxelModel& model, Vec3i brick, const F& f) {
    const Vec3i low = brick * kBrickSize, count = min(model.size() - low, Vec3i{kBrickSize, kBrickSize, kBrickSize});
    for (int z = 0; z < count.z; ++z)
        for (int y = 0; y < count.y; ++y)
            if (f(model.offset(low + Vec3i{0, y, z}), brick_offset({0, y, z}), static_cast<size_t>(count.x))) return true;
    return false;
}

bool differs(const VoxelModel* before, const VoxelModel* after, Vec3i brick) {
    if (before == after) return false;
    static constexpr std::array<uint8_t, kBrickSize> nothing{};
    const VoxelModel& either = before ? *before : *after;
    return any_row(either, brick, [&](size_t at, size_t, size_t count) {
        return std::memcmp(before ? &before->cells()[at] : nothing.data(), after ? &after->cells()[at] : nothing.data(), count) != 0;
    });
}

Brick brick_of(const VoxelModel& model, const VoxelModel* marks, Vec3i brick) {
    Brick out{};
    any_row(model, brick, [&](size_t from, size_t to, size_t count) {
        for (size_t x = 0; x < count; ++x)
            if (const uint8_t color = model.cells()[from + x]) out[to + x] = {color, static_cast<uint8_t>(marks && marks->cells()[from + x] ? 1 : 0)};
        return false;
    });
    mark_gaps(out);
    return out;
}

bool is_empty(const VoxelModel* model, Vec3i brick) {
    return !model || !any_row(*model, brick, [&](size_t at, size_t, size_t count) {
        const auto row = model->cells().subspan(at, count);
        return std::any_of(row.begin(), row.end(), [](uint8_t c) { return c != 0; });
    });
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
    if (model && marks && marks->size() != model->size()) throw InvalidArgument("highlight marks do not match the model");
    const Vec3i bricks = model ? bricks_for(model->size()) : Vec3i{1, 1, 1};
    Change change;
    if (!model || !model_ || model->size() != model_->size()) {
        map_ = {{}, bricks, std::vector<uint32_t>(static_cast<size_t>(volume(bricks))), {}};
        map_.atlas.reserve(map_.index.size());
        unused_.clear();
        model_ = marks_ = nullptr;
        change.index = true;
    }

    enum class Fate : uint8_t { Same, Emptied, Filled };
    std::vector<Fate> fates(map_.index.size(), Fate::Same);
    parallel_for(bricks.z, [&](int z) {
        for_each_cell({bricks.x, bricks.y, 1}, [&](Vec3i b) {
            b.z = z;
            if (differs(model_.get(), model.get(), b) || differs(marks_.get(), marks.get(), b)) fates[index_offset(bricks, b)] = is_empty(model.get(), b) ? Fate::Emptied : Fate::Filled;
        });
    });
    struct Update {
        Vec3i brick;
        uint32_t id;
    };
    std::vector<Update> updates;
    size_t at = 0;
    for_each_cell(bricks, [&](Vec3i b) {
        uint32_t& entry = map_.index[at];
        const Fate fate = fates[at++];
        const bool was_filled = entry & kBrickOccupied;
        if (fate == Fate::Emptied && was_filled) {
            unused_.push_back(entry & ~kBrickOccupied);
            entry = 0;
            change.index = true;
        }
        if (fate != Fate::Filled) return;
        if (!was_filled) {
            if (unused_.empty()) {
                unused_.push_back(static_cast<uint32_t>(map_.atlas.size()));
                map_.atlas.emplace_back();
            }
            entry = kBrickOccupied | unused_.back();
            unused_.pop_back();
            change.index = true;
        }
        updates.push_back({b, entry & ~kBrickOccupied});
    });
    parallel_for(static_cast<int>(updates.size() + 63) / 64, [&](int batch) {
        const size_t first = static_cast<size_t>(batch) * 64;
        for (size_t i = first; i < std::min(first + 64, updates.size()); ++i) map_.atlas[updates[i].id] = brick_of(*model, marks.get(), updates[i].brick);
    });
    if (change.index) fill_distances(map_);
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
    const Vec3i bricks = bricks_for(all->size());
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
