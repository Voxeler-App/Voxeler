#include "brush.hpp"

#include <cstdlib>

#include "edit_ops.hpp"

namespace vxl {
namespace {

template <typename Accept>
VoxelModel flood(const VoxelModel& model, Vec3i start, std::span<const Vec3i> steps, const Accept& accept) {
    VoxelModel marks(model.size());
    if (!model.contains(start) || !accept(start)) return marks;
    marks.set(start, 1);
    std::vector<Vec3i> open{start};
    while (!open.empty()) {
        const Vec3i from = open.back();
        open.pop_back();
        for (const Vec3i step : steps) {
            const Vec3i p = from + step;
            if (!model.contains(p) || marks.at(p) || !accept(p)) continue;
            marks.set(p, 1);
            open.push_back(p);
        }
    }
    return marks;
}

void require_diameter(int diameter) {
    if (diameter < 1 || diameter > kMaxBrushSize) throw InvalidArgument("brush diameter out of range: " + std::to_string(diameter));
}

int wrapped(int i, int size) { return ((i % size) + size) % size; }

// Applies write(cell, color) wherever the tile has a color. Without `fills`, empty cells stay as they are.
template <typename Write>
VoxelModel printed(const VoxelModel& model, std::span<const Print> prints, bool fills, const Write& write) {
    VoxelModel out = model;
    for (const Print& print : prints) {
        const Vec3i size = print.tile.size();
        const bool plain = volume(size) == 1;
        const uint8_t ink = print.tile.at({});
        if (plain && ink == 0) continue;
        for (const Box& box : print.boxes) {
            const Box inside = overlap(box, out.box());
            if (std::min({inside.size().x, inside.size().y, inside.size().z}) <= 0) continue;
            const Vec3i low = block_of(inside.lo), high = block_of(inside.hi - Vec3i{1, 1, 1});
            for_each_cell(high - low + Vec3i{1, 1, 1}, [&](Vec3i b) {
                b = b + low;
                if (!fills && !out.block(b)) return;
                Block& cells = out.edit_block(b);
                const Box part = overlap(block_box(b), inside);
                for (int z = part.lo.z; z < part.hi.z; ++z)
                    for (int y = part.lo.y; y < part.hi.y; ++y) {
                        uint8_t* row = &cells[cell_in_block({0, y, z})];
                        const int first = part.lo.x & 15, last = first + part.size().x;
                        if (plain) {
                            for (int x = first; x < last; ++x) row[x] = write(row[x], ink);
                            continue;
                        }
                        Vec3i at{wrapped(part.lo.x - print.origin.x, size.x), wrapped(y - print.origin.y, size.y), wrapped(z - print.origin.z, size.z)};
                        for (int x = first; x < last; ++x) {
                            if (const uint8_t color = print.tile.at(at)) row[x] = write(row[x], color);
                            if (++at.x == size.x) at.x = 0;
                        }
                    }
                out.drop_if_empty(b);
            });
        }
    }
    return out;
}

}  // namespace

Boxes cube_boxes(int diameter) {
    require_diameter(diameter);
    const Vec3i lo = Vec3i{1, 1, 1} * -(diameter / 2);
    return {{lo, lo + Vec3i{diameter, diameter, diameter}}};
}

Boxes ball_boxes(int diameter) {
    require_diameter(diameter);
    Boxes out;
    const int low = -(diameter / 2);
    // Doubled distances from the center, so they are whole numbers.
    const auto squared = [&](int i) { return (2 * i + 1 - diameter) * (2 * i + 1 - diameter); };
    for (int z = 0; z < diameter; ++z)
        for (int y = 0; y < diameter; ++y) {
            int x = 0;
            while (x < diameter && squared(x) + squared(y) + squared(z) > diameter * diameter) ++x;
            if (x * 2 < diameter) out.push_back({{low + x, low + y, low + z}, {low + diameter - x, low + y + 1, low + z + 1}});
        }
    return out;
}

std::vector<Vec3i> line_cells(Vec3i a, Vec3i b) {
    const Vec3i d = b - a;
    const int steps = std::max({std::abs(d.x), std::abs(d.y), std::abs(d.z)});
    std::vector<Vec3i> out{a};
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        out.push_back(a + floor_to_int(to_float(d) * t + Vec3f{0.5f, 0.5f, 0.5f}));
    }
    return out;
}

VoxelModel face_marks(const VoxelModel& model, Vec3i cell, Vec3i normal) {
    std::vector<Vec3i> steps;
    for (int a = 0; a < 3; ++a)
        if (normal[a] == 0) steps.insert(steps.end(), {unit_axis(a), -unit_axis(a)});
    return flood(model, cell, steps, [&](Vec3i p) { return model.at(p) != 0 && model.get(p + normal) == 0; });
}

VoxelModel region_marks(const VoxelModel& model, Vec3i cell) {
    constexpr std::array<Vec3i, 6> steps{Vec3i{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const uint8_t color = model.get(cell);
    return flood(model, cell, steps, [&](Vec3i p) { return color != 0 && model.at(p) == color; });
}

VoxelModel color_marks(const VoxelModel& model, uint8_t color) {
    std::array<uint8_t, 256> map{};
    if (color != 0) map[color] = 1;
    return remapped(model, map);
}

Boxes runs_of(const VoxelModel& model) {
    Boxes out;
    for_each_voxel(model, [&](Vec3i p, uint8_t) {
        if (!out.empty() && out.back().hi == p + Vec3i{0, 1, 1}) ++out.back().hi.x;
        else out.push_back(box_between(p, p));
    });
    return out;
}

Print colored(Boxes boxes, uint8_t color) {
    Print print{std::move(boxes), VoxelModel({1, 1, 1})};
    print.tile.set({}, color);
    return print;
}

Print moved(Print print, Vec3i delta) {
    for (Box& b : print.boxes) b = moved(b, delta);
    print.origin = print.origin + delta;
    return print;
}

std::optional<Box> bounds_of(std::span<const Print> prints) {
    std::optional<Box> out;
    for (const Print& p : prints)
        for (const Box& b : p.boxes) out = joined(out, b);
    return out;
}

std::vector<Print> with_mirrors(Print print, Vec3i model_size, std::array<bool, 3> axes) {
    std::vector<Print> out{std::move(print)};
    for (int a = 0; a < 3; ++a) {
        if (!axes[static_cast<size_t>(a)]) continue;
        const size_t count = out.size();
        for (size_t i = 0; i < count; ++i) {
            Print other{out[i].boxes, transformed(out[i].tile, reflection(a)), out[i].origin};
            other.origin[a] = model_size[a] - other.origin[a] - other.tile.size()[a];
            for (Box& b : other.boxes) {
                const int low = b.lo[a];
                b.lo[a] = model_size[a] - b.hi[a];
                b.hi[a] = model_size[a] - low;
            }
            out.push_back(std::move(other));
        }
    }
    return out;
}

VoxelModel attach(const VoxelModel& model, std::span<const Print> prints) {
    return printed(model, prints, true, [](uint8_t old, uint8_t color) { return old ? old : color; });
}
VoxelModel paint(const VoxelModel& model, std::span<const Print> prints) {
    return printed(model, prints, false, [](uint8_t old, uint8_t color) { return old ? color : old; });
}
VoxelModel erase(const VoxelModel& model, std::span<const Print> prints) {
    return printed(model, prints, false, [](uint8_t, uint8_t) { return uint8_t{0}; });
}
VoxelModel marked(const VoxelModel& marks, std::span<const Print> prints) {
    return printed(marks, prints, true, [](uint8_t, uint8_t) { return uint8_t{1}; });
}

}  // namespace vxl
