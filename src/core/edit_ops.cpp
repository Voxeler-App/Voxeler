#include "edit_ops.hpp"

#include <cstdlib>

namespace vxl {

std::optional<Bounds> content_bounds(const VoxelModel& model) {
    Bounds b{model.size(), {-1, -1, -1}};
    for_each_voxel(model, [&](Vec3i p, uint8_t) {
        b.lo = min(b.lo, p);
        b.hi = max(b.hi, p);
    });
    if (b.hi.x < 0) return std::nullopt;
    return b;
}

Rotation quarter_turn(int axis) {
    switch (axis) {
        case 0: return {{Vec3i{1, 0, 0}, Vec3i{0, 0, -1}, Vec3i{0, 1, 0}}};
        case 1: return {{Vec3i{0, 0, 1}, Vec3i{0, 1, 0}, Vec3i{-1, 0, 0}}};
        case 2: return {{Vec3i{0, -1, 0}, Vec3i{1, 0, 0}, Vec3i{0, 0, 1}}};
        default: throw InvalidArgument("axis out of range: " + std::to_string(axis));
    }
}

Rotation reflection(int axis) {
    if (axis < 0 || axis > 2) throw InvalidArgument("axis out of range: " + std::to_string(axis));
    Rotation r;
    r.rows[static_cast<size_t>(axis)] = -r.rows[static_cast<size_t>(axis)];
    return r;
}

// Rotates about the center, in doubled coordinates so cell centers stay integral.
VoxelModel transformed(const VoxelModel& model, const Rotation& rotation) {
    const Vec3i size = model.size();
    const Vec3i turned = rotation * size;
    const Vec3i new_size{std::abs(turned.x), std::abs(turned.y), std::abs(turned.z)};
    VoxelModel out(new_size);
    constexpr Vec3i one{1, 1, 1};
    for_each_voxel(model, [&](Vec3i p, uint8_t c) { out.set((rotation * (p * 2 + one - size) + new_size - one) / 2, c); });
    return out;
}

Rotation turn_from_up(Vec3i normal) {
    const Rotation x = quarter_turn(0), y = quarter_turn(1);
    for (const Rotation& r : {Rotation{}, x, x * x, x * x * x, y, y * y * y})
        if (r * Vec3i{0, 0, 1} == normal) return r;
    throw InvalidArgument("not a face normal");
}

Rotation turn_onto_face(Vec3i normal) {
    if (dot(normal, normal) != 1) throw InvalidArgument("not a face normal");
    const Vec3i up = normal.z != 0 ? Vec3i{0, 1, 0} : Vec3i{0, 0, 1};
    return Rotation{{cross(up, normal), up, normal}}.transposed();
}

VoxelModel shifted_wrapping(const VoxelModel& model, Vec3i delta) {
    const Vec3i size = model.size();
    VoxelModel out(size);
    for_each_voxel(model, [&](Vec3i p, uint8_t c) {
        Vec3i q = p + delta;
        for (int a = 0; a < 3; ++a) q[a] = ((q[a] % size[a]) + size[a]) % size[a];
        out.set(q, c);
    });
    return out;
}

VoxelModel resized(const VoxelModel& model, Vec3i size, Vec3i content_offset) {
    VoxelModel out(size);
    for_each_voxel(model, [&](Vec3i p, uint8_t c) {
        if (const Vec3i q = p + content_offset; out.contains(q)) out.set(q, c);
    });
    return out;
}

VoxelModel fitted(const VoxelModel& model) {
    const auto b = content_bounds(model);
    return b ? resized(model, b->hi - b->lo + Vec3i{1, 1, 1}, -b->lo) : model;
}

VoxelModel hollowed(const VoxelModel& model) {
    VoxelModel out = model;
    for_each_voxel(model, [&](Vec3i p, uint8_t) {
        for (int a = 0; a < 3; ++a)
            if (model.get(p + unit_axis(a)) == 0 || model.get(p - unit_axis(a)) == 0) return;
        out.set(p, 0);
    });
    return out;
}

VoxelModel upscaled(const VoxelModel& model, int factor) {
    if (factor < 1 || factor > kMaxModelSize) throw InvalidArgument("scale factor out of range: " + std::to_string(factor));
    VoxelModel out(model.size() * factor);
    for_each_cell(out.size(), [&](Vec3i p) { out.set(p, model.at(p / factor)); });
    return out;
}

VoxelModel scaled(const VoxelModel& model, Vec3i size) {
    VoxelModel out(size);
    const Vec3i from = model.size();
    size_t i = 0;
    for_each_cell(size, [&](Vec3i p) {
        Vec3i source;
        for (int a = 0; a < 3; ++a) source[a] = (2 * p[a] + 1) * from[a] / (2 * size[a]);
        out.cells()[i++] = model.at(source);
    });
    return out;
}

VoxelModel repeated(const VoxelModel& model, Vec3i counts) {
    const Vec3i size = model.size();
    if (std::min({counts.x, counts.y, counts.z}) < 1 || std::max({counts.x, counts.y, counts.z}) > kMaxModelSize) throw InvalidArgument("repeat counts must be 1 to " + std::to_string(kMaxModelSize));
    VoxelModel out(size * counts);
    for_each_cell(counts, [&](Vec3i n) { for_each_voxel(model, [&](Vec3i p, uint8_t c) { out.set(p + n * size, c); }); });
    return out;
}

VoxelModel recolored(const VoxelModel& model, uint8_t from, uint8_t to) {
    VoxelModel out = model;
    for (uint8_t& c : out.cells())
        if (c == from) c = to;
    return out;
}

std::optional<Patch> copy_cells(const VoxelModel& model, std::span<const Vec3i> cells) {
    Vec3i lo = model.size(), hi{-1, -1, -1};
    for (const Vec3i p : cells)
        if (model.get(p) != 0) lo = min(lo, p), hi = max(hi, p);
    if (hi.x < 0) return std::nullopt;
    Patch patch{lo, VoxelModel(hi - lo + Vec3i{1, 1, 1})};
    for (const Vec3i p : cells)
        if (const uint8_t c = model.get(p)) patch.voxels.set(p - lo, c);
    return patch;
}

VoxelModel pasted(const VoxelModel& model, const Patch& patch) {
    VoxelModel out = model;
    for_each_voxel(patch.voxels, [&](Vec3i p, uint8_t c) {
        if (const Vec3i q = p + patch.origin; out.contains(q)) out.set(q, c);
    });
    return out;
}

VoxelModel moved_cells(const VoxelModel& model, std::span<const Vec3i> cells, Vec3i delta) {
    auto patch = copy_cells(model, cells);
    if (!patch) return model;
    patch->origin = patch->origin + delta;
    return pasted(erase(model, cells), *patch);
}

}  // namespace vxl
