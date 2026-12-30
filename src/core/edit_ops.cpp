#include "edit_ops.hpp"

#include <algorithm>
#include <array>

namespace vxl {

std::optional<Box> content_bounds(const VoxelModel& model) {
    Vec3i lo = model.size(), hi{-1, -1, -1};
    for_each_voxel(model, [&](Vec3i p, uint8_t) {
        lo = min(lo, p);
        hi = max(hi, p);
    });
    if (hi.x < 0) return std::nullopt;
    return box_between(lo, hi);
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

VoxelModel transformed(const VoxelModel& model, const Rotation& rotation) {
    if (rotation == Rotation{}) return model;
    constexpr Vec3i one{1, 1, 1};
    const Vec3i size = model.size(), to = turned_size(size, rotation);
    VoxelModel out(to);
    // Doubled coordinates about the center keep cell centers whole. A step along an axis of the model is a fixed step in the result.
    const Vec3i first = (rotation * (one - size) + to - one) / 2, step = rotation.transposed() * Vec3i{1, to.x, to.x * to.y};
    const auto start = static_cast<std::ptrdiff_t>(out.offset(first));
    for_each_voxel(model, [&](Vec3i p, uint8_t c) { out.cells()[static_cast<size_t>(start + dot(p, step))] = c; });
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
    Vec3i by;
    for (int a = 0; a < 3; ++a) by[a] = ((delta[a] % size[a]) + size[a]) % size[a];
    VoxelModel out(size);
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y) {
            const uint8_t* from = model.row({0, y, z});
            std::rotate_copy(from, from + (size.x - by.x) % size.x, from + size.x, out.row({0, (y + by.y) % size.y, (z + by.z) % size.z}));
        }
    return out;
}

VoxelModel resized(const VoxelModel& model, Vec3i size, Vec3i content_offset) {
    VoxelModel out(size);
    const Box kept = overlap(moved(model.box(), content_offset), out.box());
    for (int z = kept.lo.z; z < kept.hi.z; ++z)
        for (int y = kept.lo.y; y < kept.hi.y && kept.size().x > 0; ++y) std::copy_n(model.row(Vec3i{kept.lo.x, y, z} - content_offset), kept.size().x, out.row({kept.lo.x, y, z}));
    return out;
}

VoxelModel fitted(const VoxelModel& model) {
    const auto b = content_bounds(model);
    return b ? resized(model, b->size(), -b->lo) : model;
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

VoxelModel scaled(const VoxelModel& model, Vec3i size) {
    VoxelModel out(size);
    const Vec3i from = model.size();
    std::array<std::vector<int>, 3> source;
    for (int a = 0; a < 3; ++a)
        for (int i = 0; i < size[a]; ++i) source[static_cast<size_t>(a)].push_back((2 * i + 1) * from[a] / (2 * size[a]));
    size_t i = 0;
    for (const int z : source[2])
        for (const int y : source[1]) {
            const uint8_t* row = model.row({0, y, z});
            for (const int x : source[0]) out.cells()[i++] = row[x];
        }
    return out;
}

VoxelModel repeated(const VoxelModel& model, Vec3i counts) {
    const Vec3i size = model.size();
    if (std::min({counts.x, counts.y, counts.z}) < 1 || std::max({counts.x, counts.y, counts.z}) > kMaxModelSize) throw InvalidArgument("repeat counts must be 1 to " + std::to_string(kMaxModelSize));
    VoxelModel out(size * counts);
    for_each_cell({counts.x, out.size().y, out.size().z}, [&](Vec3i p) { std::copy_n(model.row({0, p.y % size.y, p.z % size.z}), size.x, out.row({p.x * size.x, p.y, p.z})); });
    return out;
}

VoxelModel recolored(const VoxelModel& model, uint8_t from, uint8_t to) {
    VoxelModel out = model;
    for (uint8_t& c : out.cells())
        if (c == from) c = to;
    return out;
}

std::optional<Patch> lifted(const VoxelModel& model, const VoxelModel& marks) {
    VoxelModel chosen = model;
    for (size_t i = 0; i < marks.cells().size(); ++i)
        if (!marks.cells()[i]) chosen.cells()[i] = 0;
    const auto box = content_bounds(chosen);
    if (!box) return std::nullopt;
    return Patch{box->lo, resized(chosen, box->size(), -box->lo)};
}

VoxelModel without_marked(const VoxelModel& model, const VoxelModel& marks) {
    VoxelModel out = model;
    for (size_t i = 0; i < marks.cells().size(); ++i)
        if (marks.cells()[i]) out.cells()[i] = 0;
    return out;
}

VoxelModel painted(const VoxelModel& model, const VoxelModel& marks, uint8_t color) {
    VoxelModel out = model;
    for (size_t i = 0; i < marks.cells().size(); ++i)
        if (marks.cells()[i] && out.cells()[i]) out.cells()[i] = color;
    return out;
}

VoxelModel pasted(const VoxelModel& model, const Patch& patch) {
    VoxelModel out = model;
    for_each_voxel(patch.voxels, [&](Vec3i p, uint8_t c) {
        if (const Vec3i q = p + patch.origin; out.contains(q)) out.set(q, c);
    });
    return out;
}

VoxelModel marks_under(const Patch& patch, Vec3i model_size) {
    VoxelModel marks = resized(patch.voxels, model_size, patch.origin);
    for (uint8_t& c : marks.cells()) c = c ? 1 : 0;
    return marks;
}

}  // namespace vxl
