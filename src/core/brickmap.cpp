#include "brickmap.hpp"

#include <algorithm>
#include <limits>

#include "scene.hpp"

namespace vxl {
namespace {

constexpr int64_t kMaxIndexCells = int64_t{1} << 26;
constexpr int kMaxBricks = 1 << 19;
constexpr uint32_t kMaxDistance = 64;
constexpr int kAtlasSide = kAtlasBricks * kBrickSize;

Vec3i brick_origin(uint32_t id) {
    const int i = static_cast<int>(id);
    return Vec3i{i % kAtlasBricks, (i / kAtlasBricks) % kAtlasBricks, i / (kAtlasBricks * kAtlasBricks)} * kBrickSize;
}

size_t atlas_offset(Vec3i p) {
    return static_cast<size_t>(p.x) + static_cast<size_t>(kAtlasSide) * (static_cast<size_t>(p.y) + static_cast<size_t>(kAtlasSide) * static_cast<size_t>(p.z));
}

class Builder {
public:
    Builder(Vec3i origin, Vec3i size) {
        map_.origin = origin;
        map_.bricks = (size + Vec3i{kBrickSize - 1, kBrickSize - 1, kBrickSize - 1}) / kBrickSize;
        if (volume(map_.bricks) > kMaxIndexCells) throw InvalidArgument("scene is too large to display");
        map_.index.assign(static_cast<size_t>(volume(map_.bricks)), 0);
        map_.atlas_size = {kAtlasSide, kAtlasSide, 0};
        grow();
    }

    void set(Vec3i local, Texel texel) {
        uint32_t& entry = map_.index[index_offset(local / kBrickSize)];
        if (entry == 0) {
            if (map_.brick_count == kMaxBricks) throw InvalidArgument("scene has too many voxels to display");
            const auto id = static_cast<uint32_t>(map_.brick_count++);
            entry = kBrickOccupied | id;
            if (brick_origin(id).z >= map_.atlas_size.z) grow();
        }
        const Vec3i inner{local.x % kBrickSize, local.y % kBrickSize, local.z % kBrickSize};
        map_.atlas[atlas_offset(brick_origin(entry & ~kBrickOccupied) + inner)] = texel;
    }

    BrickMap finish() && {
        fill_distances();
        return std::move(map_);
    }

private:
    size_t index_offset(Vec3i b) const {
        return static_cast<size_t>(b.x) + static_cast<size_t>(map_.bricks.x) * (static_cast<size_t>(b.y) + static_cast<size_t>(map_.bricks.y) * static_cast<size_t>(b.z));
    }

    void grow() {
        map_.atlas_size.z += kBrickSize;
        map_.atlas.resize(static_cast<size_t>(volume(map_.atlas_size)));
    }

    // Two raster passes over the 26-neighborhood give exact Chebyshev distances.
    void fill_distances() {
        for (uint32_t& e : map_.index)
            if (e == 0) e = kMaxDistance;
        const Vec3i n = map_.bricks;
        const auto relax = [&](Vec3i p, int direction) {
            uint32_t& entry = map_.index[index_offset(p)];
            if (entry & kBrickOccupied) return;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if ((dz * 9 + dy * 3 + dx) * direction >= 0) continue;
                        const Vec3i q = p + Vec3i{dx, dy, dz};
                        if (q.x < 0 || q.y < 0 || q.z < 0 || q.x >= n.x || q.y >= n.y || q.z >= n.z) continue;
                        const uint32_t other = map_.index[index_offset(q)];
                        entry = std::min(entry, (other & kBrickOccupied ? 0u : other) + 1u);
                    }
        };
        for_each_cell(n, [&](Vec3i p) { relax(p, 1); });
        for_each_cell(n, [&](Vec3i p) { relax(n - Vec3i{1, 1, 1} - p, -1); });
    }

    BrickMap map_;
};

}  // namespace

BrickMap brickmap_of_model(const VoxelModel& model, const std::vector<uint8_t>& highlight_mask) {
    if (!highlight_mask.empty() && highlight_mask.size() != model.cells().size()) throw InvalidArgument("highlight mask does not match the model");
    Builder b({}, model.size());
    for_each_voxel(model, [&](Vec3i p, uint8_t c) {
        b.set(p, {c, highlight_mask.empty() ? uint8_t{0} : highlight_mask[model.offset(p)]});
    });
    return std::move(b).finish();
}

BrickMap brickmap_of_scene(const Document& doc, int frame, const std::vector<int>& highlighted_nodes) {
    constexpr int kFar = std::numeric_limits<int>::max();
    Vec3i lo{kFar, kFar, kFar}, hi{-kFar, -kFar, -kFar};
    const std::vector<Instance> instances = flatten(doc, frame);
    for (const Instance& i : instances) {
        if (!i.visible) continue;
        const WorldBounds b = instance_bounds(doc, i);
        lo = min(lo, b.lo);
        hi = max(hi, b.hi);
    }
    if (hi.x < lo.x) return Builder({}, {1, 1, 1}).finish();
    Builder builder(lo, hi - lo);
    for (const Instance& i : instances) {
        if (!i.visible) continue;
        const VoxelModel& model = *doc.models[static_cast<size_t>(i.model)];
        const bool marked = std::find(highlighted_nodes.begin(), highlighted_nodes.end(), i.node) != highlighted_nodes.end();
        for_each_voxel(model, [&](Vec3i p, uint8_t c) {
            builder.set(world_cell(i, model.size(), p) - lo, {c, marked ? uint8_t{1} : uint8_t{0}});
        });
    }
    return std::move(builder).finish();
}

Texel texel_at(const BrickMap& map, Vec3i p) {
    const Vec3i b = p / kBrickSize;
    const size_t i = static_cast<size_t>(b.x) + static_cast<size_t>(map.bricks.x) * (static_cast<size_t>(b.y) + static_cast<size_t>(map.bricks.y) * static_cast<size_t>(b.z));
    const uint32_t entry = map.index[i];
    if (!(entry & kBrickOccupied)) return {};
    return map.atlas[atlas_offset(brick_origin(entry & ~kBrickOccupied) + (p - b * kBrickSize))];
}

}  // namespace vxl
