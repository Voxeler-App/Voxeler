#include "edges.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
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

// Exact, one axis after the other: the nearest in the row, then in the plane, then in space.
std::vector<Near> nearest(Vec3i size, int reach, const std::function<uint8_t(size_t)>& source) {
    if (reach < 1 || reach > kMaxReach) throw InvalidArgument("distance out of range 1.." + std::to_string(kMaxReach) + ": " + std::to_string(reach));
    const size_t row = static_cast<size_t>(size.x), plane = row * static_cast<size_t>(size.y);
    std::vector<Near> found(plane * static_cast<size_t>(size.z));
    const int limit = reach * reach;
    parallel_for(size.z, [&](int z) {
        for (size_t start = plane * static_cast<size_t>(z); start < plane * static_cast<size_t>(z + 1); start += row) {
            const auto sweep = [&](int from, int to, int step) {
                int away = kFar;
                uint8_t color = 0;
                for (int x = from; x != to; x += step) {
                    const size_t at = start + static_cast<size_t>(x);
                    if (const uint8_t c = source(at)) away = 0, color = c;
                    else if (away < reach) ++away;
                    else away = kFar;
                    if (away != kFar && away * away < found[at].squared) found[at] = {away * away, color};
                }
            };
            sweep(0, size.x, 1);
            sweep(size.x - 1, -1, -1);
        }
    });
    const auto along = [&](int lines, int length, size_t step, const auto& line_start) {
        parallel_for(lines, [&, length, step](int line) {
            std::vector<Near> before(row * static_cast<size_t>(length));
            const size_t start = line_start(line);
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
        });
    };
    along(size.z, size.y, row, [&](int z) { return plane * static_cast<size_t>(z); });
    along(size.y, size.z, plane, [&](int y) { return row * static_cast<size_t>(y); });
    return found;
}

// How deep each voxel lies below the surface, squared.
std::vector<Near> depths(const VoxelModel& model, int reach) {
    const Vec3i size = model.size();
    std::vector<Near> out = nearest(size, reach, [cells = model.cells()](size_t at) -> uint8_t { return cells[at] == 0; });
    for_each_voxel(model, [&](Vec3i p, uint8_t) {
        int outside = kMaxReach + 1;
        for (int a = 0; a < 3; ++a) outside = std::min({outside, p[a] + 1, size[a] - p[a]});
        int& squared = out[model.offset(p)].squared;
        if (outside <= reach) squared = std::min(squared, outside * outside);
    });
    return out;
}

std::vector<Near> depths_in_marks(const VoxelModel& model, const VoxelModel& marks, int reach) {
    if (marks.size() != model.size()) throw InvalidArgument("the marks do not fit the object");
    return nearest(model.size(), reach, [cells = model.cells(), chosen = marks.cells()](size_t at) -> uint8_t { return cells[at] != 0 && chosen[at] == 0; });
}

VoxelModel without_edge(const VoxelModel& model, const std::vector<Near>& depth) {
    VoxelModel out = model;
    for (size_t i = 0; i < depth.size(); ++i)
        if (depth[i].squared != kFar) out.cells()[i] = 0;
    return out;
}

VoxelModel with_thin_edge(const VoxelModel& model, const std::vector<Near>& depth, int reach) {
    VoxelModel out = model;
    for_each_voxel(model, [&](Vec3i p, uint8_t) {
        const int squared = depth[model.offset(p)].squared;
        if (squared != kFar && unit(hash(p.x, p.y, p.z)) * static_cast<float>(reach + 1) >= std::sqrt(static_cast<float>(squared))) out.set(p, 0);
    });
    return out;
}

}  // namespace

Patch dilated(const VoxelModel& model, int reach) {
    const auto content = content_bounds(model);
    if (!content) return {{}, model};
    Vec3i size = model.size(), before;
    for (int a = 0; a < 3; ++a) {
        const int room = kMaxModelSize - size[a];
        before[a] = std::clamp(reach - content->lo[a], 0, room);
        size[a] += before[a] + std::clamp(content->hi[a] + reach - size[a], 0, room - before[a]);
    }
    VoxelModel out = resized(model, size, before);
    const std::vector<Near> near = nearest(size, reach, [cells = out.cells()](size_t at) { return cells[at]; });
    for (size_t i = 0; i < near.size(); ++i)
        if (near[i].squared != kFar) out.cells()[i] = near[i].color;
    return {-before, std::move(out)};
}

VoxelModel eroded(const VoxelModel& model, int reach) { return without_edge(model, depths(model, reach)); }
VoxelModel feathered(const VoxelModel& model, int reach) { return with_thin_edge(model, depths(model, reach), reach); }

VoxelModel dilated_marks(const VoxelModel& model, const VoxelModel& marks, int reach) {
    if (marks.size() != model.size()) throw InvalidArgument("the marks do not fit the object");
    const std::vector<Near> near = nearest(model.size(), reach, [cells = marks.cells()](size_t at) { return cells[at]; });
    VoxelModel out(model.size());
    for (size_t i = 0; i < near.size(); ++i) out.cells()[i] = near[i].squared != kFar && model.cells()[i] ? 1 : 0;
    return out;
}

VoxelModel eroded_marks(const VoxelModel& model, const VoxelModel& marks, int reach) { return without_edge(marks, depths_in_marks(model, marks, reach)); }
VoxelModel feathered_marks(const VoxelModel& model, const VoxelModel& marks, int reach) { return with_thin_edge(marks, depths_in_marks(model, marks, reach), reach); }

}  // namespace vxl
