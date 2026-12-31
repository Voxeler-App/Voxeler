#include "edges.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "parallel.hpp"
#include "random.hpp"

namespace vxl {
namespace {

constexpr int kFar = std::numeric_limits<int>::max();

struct Near {
    int squared = kFar;  // distance to the nearest source within reach
    uint8_t color = 0;   // of that source
};

// Exact, one axis after the other: the nearest in the row, then in the plane, then in space. Sources are cells that are not 0.
std::vector<Near> nearest(Vec3i size, int reach, std::span<const uint8_t> sources) {
    const size_t row = static_cast<size_t>(size.x), plane = row * static_cast<size_t>(size.y);
    std::vector<Near> found(sources.size());
    const int limit = reach * reach;
    for (size_t start = 0; start < found.size(); start += row) {
        const auto sweep = [&](int from, int to, int step) {
            int away = kFar;
            uint8_t color = 0;
            for (int x = from; x != to; x += step) {
                const size_t at = start + static_cast<size_t>(x);
                if (const uint8_t c = sources[at]) away = 0, color = c;
                else if (away < reach) ++away;
                else away = kFar;
                if (away != kFar && away * away < found[at].squared) found[at] = {away * away, color};
            }
        };
        sweep(0, size.x, 1);
        sweep(size.x - 1, -1, -1);
    }
    std::vector<Near> before;
    const auto along = [&](size_t start, int length, size_t step) {
        before.resize(row * static_cast<size_t>(length));
        for (int i = 0; i < length; ++i) std::copy_n(&found[start + step * static_cast<size_t>(i)], row, &before[row * static_cast<size_t>(i)]);
        for (int i = 0; i < length; ++i)
            for (int j = std::max(0, i - reach); j < std::min(length, i + reach + 1); ++j) {
                if (i == j) continue;
                const int apart = (i - j) * (i - j);
                const Near* from = &before[row * static_cast<size_t>(j)];
                Near* to = &found[start + step * static_cast<size_t>(i)];
                for (size_t x = 0; x < row; ++x)
                    if (from[x].squared <= limit - apart && from[x].squared + apart < to[x].squared) to[x] = {from[x].squared + apart, from[x].color};
            }
    };
    for (int z = 0; z < size.z; ++z) along(plane * static_cast<size_t>(z), size.y, row);
    for (int y = 0; y < size.y; ++y) along(row * static_cast<size_t>(y), size.z, plane);
    return found;
}

// Parts of the model are worked on at once, each with as much around it as the distance reaches.
constexpr int kPartBlocks = 4;

bool any_block(const VoxelModel& model, const Box& cells) {
    const Vec3i low = block_of(max(cells.lo, Vec3i{})), high = block_of(min(cells.hi, model.size()) - Vec3i{1, 1, 1});
    for (int z = low.z; z <= high.z; ++z)
        for (int y = low.y; y <= high.y; ++y)
            for (int x = low.x; x <= high.x; ++x)
                if (model.block({x, y, z})) return true;
    return false;
}

// `source(color, mark)` is not 0 where distances count from. `result(cell, color, mark, nearest)` is what a cell becomes.
// Only looks at parts within reach of a voxel.
template <typename Source, typename Result>
VoxelModel by_distance(const VoxelModel& model, const VoxelModel* marks, int reach, const Source& source, const Result& result) {
    if (reach < 1 || reach > kMaxReach) throw InvalidArgument("distance out of range 1.." + std::to_string(kMaxReach) + ": " + std::to_string(reach));
    if (marks && marks->size() != model.size()) throw InvalidArgument("the marks do not fit the object");
    const Vec3i one{1, 1, 1}, margin = one * reach;
    const int side = kPartBlocks * kBlockSize;
    std::vector<Box> parts;
    for_each_cell((model.size() + one * (side - 1)) / side, [&](Vec3i part) {
        const Box cells = overlap({part * side, (part + one) * side}, model.box());
        if (any_block(model, {cells.lo - margin, cells.hi + margin})) parts.push_back(cells);
    });
    VoxelModel out(model.size());
    // In batches, so that a large model does not need its space twice over.
    constexpr size_t kBatch = 64;
    for (size_t first = 0; first < parts.size(); first += kBatch) {
        std::vector<std::vector<uint8_t>> done(std::min(kBatch, parts.size() - first));
        parallel_for(static_cast<int>(done.size()), [&](int i) {
            const Box& part = parts[first + static_cast<size_t>(i)];
            const Box around{part.lo - margin, part.hi + margin};
            const std::vector<uint8_t> colors = dense_cells(model, around), marked = marks ? dense_cells(*marks, around) : std::vector<uint8_t>(colors.size());
            std::vector<uint8_t> sources(colors.size());
            for (size_t c = 0; c < colors.size(); ++c) sources[c] = source(colors[c], marked[c]);
            const Vec3i size = around.size();
            const std::vector<Near> near = nearest(size, reach, sources);
            std::vector<uint8_t>& cells = done[static_cast<size_t>(i)];
            cells.reserve(static_cast<size_t>(volume(part.size())));
            for_each_cell(part.size(), [&](Vec3i q) {
                const Vec3i p = q + margin;
                const size_t at = static_cast<size_t>(p.x) + static_cast<size_t>(size.x) * (static_cast<size_t>(p.y) + static_cast<size_t>(size.y) * static_cast<size_t>(p.z));
                cells.push_back(result(part.lo + q, colors[at], marked[at], near[at]));
            });
        });
        for (size_t i = 0; i < done.size(); ++i) {
            CellWriter write(out);
            size_t at = 0;
            for_each_cell(parts[first + i].size(), [&](Vec3i q) {
                if (const uint8_t c = done[i][at++]) write.set(parts[first + i].lo + q, c);
            });
        }
    }
    return out;
}

uint8_t empty_space(uint8_t color, uint8_t) { return color == 0 ? 1 : 0; }
uint8_t rest(uint8_t color, uint8_t mark) { return color != 0 && mark == 0 ? 1 : 0; }

bool survives(Vec3i cell, const Near& near, int reach) {
    return near.squared == kFar || unit(hash(cell.x, cell.y, cell.z)) * static_cast<float>(reach + 1) < std::sqrt(static_cast<float>(near.squared));
}

}  // namespace

Patch dilated(const VoxelModel& model, int reach) {
    const auto content = content_bounds(model);
    if (!content) return {{}, model};
    Vec3i size = model.size(), before;
    for (int a = 0; a < 3; ++a) {
        const int room = longest_side(size, a) - size[a];
        before[a] = std::clamp(reach - content->lo[a], 0, room);
        size[a] += before[a] + std::clamp(content->hi[a] + reach - size[a], 0, room - before[a]);
    }
    const auto own = [](uint8_t color, uint8_t) { return color; };
    return {-before, by_distance(resized(model, size, before), nullptr, reach, own, [](Vec3i, uint8_t, uint8_t, const Near& near) { return near.color; })};
}

VoxelModel eroded(const VoxelModel& model, int reach) {
    return by_distance(model, nullptr, reach, empty_space, [](Vec3i, uint8_t color, uint8_t, const Near& near) { return near.squared == kFar ? color : uint8_t{0}; });
}
VoxelModel feathered(const VoxelModel& model, int reach) {
    return by_distance(model, nullptr, reach, empty_space, [&](Vec3i cell, uint8_t color, uint8_t, const Near& near) { return survives(cell, near, reach) ? color : uint8_t{0}; });
}

VoxelModel dilated_marks(const VoxelModel& model, const VoxelModel& marks, int reach) {
    const auto own = [](uint8_t, uint8_t mark) { return mark; };
    return by_distance(model, &marks, reach, own, [](Vec3i, uint8_t color, uint8_t, const Near& near) { return static_cast<uint8_t>(color != 0 && near.squared != kFar ? 1 : 0); });
}
VoxelModel eroded_marks(const VoxelModel& model, const VoxelModel& marks, int reach) {
    return by_distance(model, &marks, reach, rest, [](Vec3i, uint8_t, uint8_t mark, const Near& near) { return near.squared == kFar ? mark : uint8_t{0}; });
}
VoxelModel feathered_marks(const VoxelModel& model, const VoxelModel& marks, int reach) {
    return by_distance(model, &marks, reach, rest, [&](Vec3i cell, uint8_t, uint8_t mark, const Near& near) { return survives(cell, near, reach) ? mark : uint8_t{0}; });
}

}  // namespace vxl
