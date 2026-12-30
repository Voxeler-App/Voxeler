#include "brush.hpp"

#include <cstdlib>

namespace vxl {
namespace {

template <typename Accept>
Cells flood(const VoxelModel& model, Vec3i start, std::span<const Vec3i> steps, const Accept& accept) {
    if (!model.contains(start) || !accept(start)) return {};
    std::vector<bool> seen(model.cells().size());
    seen[model.offset(start)] = true;
    Cells out{start};
    for (size_t i = 0; i < out.size(); ++i) {
        for (const Vec3i step : steps) {
            const Vec3i p = out[i] + step;
            if (!model.contains(p) || seen[model.offset(p)] || !accept(p)) continue;
            seen[model.offset(p)] = true;
            out.push_back(p);
        }
    }
    return out;
}

template <typename Write>
VoxelModel edited(const VoxelModel& model, std::span<const Vec3i> cells, const Write& write) {
    VoxelModel out = model;
    for (size_t i = 0; i < cells.size(); ++i)
        if (out.contains(cells[i])) out.set(cells[i], write(out.at(cells[i]), i));
    return out;
}

void require_diameter(int diameter) {
    if (diameter < 1 || diameter > kMaxModelSize) throw InvalidArgument("brush diameter out of range: " + std::to_string(diameter));
}

}  // namespace

Cells box_cells(Vec3i a, Vec3i b) {
    const Vec3i lo = min(a, b), size = max(a, b) - lo + Vec3i{1, 1, 1};
    Cells out;
    out.reserve(static_cast<size_t>(volume(size)));
    for_each_cell(size, [&](Vec3i p) { out.push_back(lo + p); });
    return out;
}

Cells line_cells(Vec3i a, Vec3i b) {
    const Vec3i d = b - a;
    const int steps = std::max({std::abs(d.x), std::abs(d.y), std::abs(d.z)});
    Cells out{a};
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        out.push_back(a + floor_to_int(to_float(d) * t + Vec3f{0.5f, 0.5f, 0.5f}));
    }
    return out;
}

Cells cube_cells(Vec3i center, int diameter) {
    require_diameter(diameter);
    const Vec3i lo = center - Vec3i{diameter / 2, diameter / 2, diameter / 2};
    return box_cells(lo, lo + Vec3i{diameter - 1, diameter - 1, diameter - 1});
}

Cells ball_cells(Vec3i center, int diameter) {
    Cells out;
    const Vec3i lo = center - Vec3i{diameter / 2, diameter / 2, diameter / 2};
    for (const Vec3i p : cube_cells(center, diameter)) {
        const Vec3i d = (p - lo) * 2 + Vec3i{1 - diameter, 1 - diameter, 1 - diameter};
        if (dot(d, d) <= diameter * diameter) out.push_back(p);
    }
    return out;
}

Cells face_cells(const VoxelModel& model, Vec3i cell, Vec3i normal) {
    std::array<Vec3i, 4> steps{};
    size_t n = 0;
    for (int a = 0; a < 3; ++a)
        if (normal[a] == 0 && n < 4) {
            steps[n++] = unit_axis(a);
            steps[n++] = -unit_axis(a);
        }
    return flood(model, cell, steps, [&](Vec3i p) { return model.at(p) != 0 && model.get(p + normal) == 0; });
}

Cells region_cells(const VoxelModel& model, Vec3i cell) {
    constexpr std::array<Vec3i, 6> steps{Vec3i{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const uint8_t color = model.get(cell);
    if (color == 0) return {};
    return flood(model, cell, steps, [&](Vec3i p) { return model.at(p) == color; });
}

Cells color_cells(const VoxelModel& model, uint8_t color) {
    Cells out;
    for_each_voxel(model, [&](Vec3i p, uint8_t c) {
        if (c == color) out.push_back(p);
    });
    return out;
}

Cells offset_cells(std::span<const Vec3i> cells, Vec3i delta) {
    Cells out;
    out.reserve(cells.size());
    for (const Vec3i p : cells) out.push_back(p + delta);
    return out;
}

Cells stamp_along(std::span<const Vec3i> centers, std::span<const Vec3i> stamp) {
    Cells out;
    out.reserve(centers.size() * stamp.size());
    for (const Vec3i c : centers)
        for (const Vec3i p : stamp) out.push_back(c + p);
    return out;
}

Cells mirror_cells(std::span<const Vec3i> cells, Vec3i size, std::array<bool, 3> axes) {
    Cells out(cells.begin(), cells.end());
    for (int a = 0; a < 3; ++a) {
        if (!axes[static_cast<size_t>(a)]) continue;
        const size_t count = out.size();
        for (size_t i = 0; i < count; ++i) {
            Vec3i p = out[i];
            p[a] = size[a] - 1 - p[a];
            out.push_back(p);
        }
    }
    return out;
}

VoxelModel attach(const VoxelModel& model, std::span<const Vec3i> cells, std::span<const uint8_t> colors) {
    if (colors.empty()) return model;
    return edited(model, cells, [&](uint8_t old, size_t i) { return old == 0 ? colors[i % colors.size()] : old; });
}
VoxelModel attach(const VoxelModel& model, std::span<const Vec3i> cells, uint8_t color) { return attach(model, cells, std::span(&color, 1)); }
VoxelModel erase(const VoxelModel& model, std::span<const Vec3i> cells) {
    return edited(model, cells, [](uint8_t, size_t) { return uint8_t{0}; });
}
VoxelModel paint(const VoxelModel& model, std::span<const Vec3i> cells, std::span<const uint8_t> colors) {
    if (colors.empty()) return model;
    return edited(model, cells, [&](uint8_t old, size_t i) {
        const uint8_t color = colors[i % colors.size()];
        return old == 0 || color == 0 ? old : color;
    });
}
VoxelModel paint(const VoxelModel& model, std::span<const Vec3i> cells, uint8_t color) { return paint(model, cells, std::span(&color, 1)); }

uint8_t tiled_color(const VoxelModel& pattern, Vec3i cell) {
    const Vec3i size = pattern.size();
    Vec3i p;
    for (int a = 0; a < 3; ++a) p[a] = ((cell[a] % size[a]) + size[a]) % size[a];
    return pattern.at(p);
}

}  // namespace vxl
