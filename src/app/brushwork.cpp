#include "brushwork.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/errors.hpp"

namespace vxl {
namespace {

Boxes moved_boxes(Boxes boxes, Vec3i delta) {
    for (Box& b : boxes) b = moved(b, delta);
    return boxes;
}

}  // namespace

int axis_of(Vec3i normal) { return normal.x != 0 ? 0 : (normal.y != 0 ? 1 : 2); }

bool Brushwork::grows_outward() const { return brush_.action == Action::Add || (brush_.action == Action::Script && brush_.tool != Tool::Region); }

Vec3i Brushwork::brush_cell(const VoxelHit& hit) const { return grows_outward() ? hit.cell + hit.normal : hit.cell; }

Vec3i Brushwork::plane_cell(Vec3i through, Vec3i normal, const Ray& local) const {
    const int axis = axis_of(normal);
    if (std::abs(local.direction[axis]) < 1e-4f) return through;
    const float t = (static_cast<float>(through[axis]) + 0.5f - local.origin[axis]) / local.direction[axis];
    if (t < 0.0f) return through;
    const Vec3i size = base_.size();
    Vec3i cell = floor_to_int(local.origin + local.direction * t);
    cell[axis] = through[axis];
    if (!grows_) return clamp(cell, Vec3i{}, size - Vec3i{1, 1, 1});
    return base_.contains(cell) || std::abs(local.direction[axis]) >= kGrazing ? cell : through;
}

// Around the origin. Even sizes are off center, so turn them with the object.
Boxes Brushwork::tip() const {
    Boxes boxes = brush_.ball ? ball_boxes(brush_.size) : cube_boxes(brush_.size);
    for (Box& b : boxes) b = turned(b, scene_to_model());
    return boxes;
}

// The scene axes, as axes of the model.
std::array<bool, 3> Brushwork::mirror_axes() const {
    std::array<bool, 3> out{};
    for (size_t a = 0; a < 3; ++a) out[static_cast<size_t>(axis_of(placed_.transform.rotation.rows[a]))] = brush_.mirror[a];
    return out;
}

Vec3i Brushwork::unturned_size() const {
    if (brush_.stamp_kind == StampKind::Flat) return {brush_.flat.size, brush_.flat.size, brush_.flat.depth};
    if (!brush_.solid) throw InvalidArgument("choose a stamp first");
    return brush_.solid->size();
}

// From the stamp to the model, for the side it is placed on.
Rotation Brushwork::stamp_turn(Vec3i normal) const {
    const Vec3i side = placed_.transform.rotation * normal;
    if (brush_.stamp_kind == StampKind::Flat) return scene_to_model() * turn_onto_face(side);
    return brush_.turn_stamp && brush_.tool == Tool::Stamp ? scene_to_model() * turn_from_up(side) : scene_to_model();
}

VoxelModel Brushwork::stamp(const Rotation& turn) const {
    if (brush_.stamp_kind == StampKind::Flat) return transformed(stamp_model(brush_.flat, brush_.color), turn);
    if (!brush_.solid) throw InvalidArgument("choose a stamp first");
    return transformed(*brush_.solid, turn);
}

// Lowest cell of a copy that stands on the clicked face, or sinks into it when erasing or painting.
Vec3i Brushwork::stamp_corner(Vec3i cell, Vec3i normal, Vec3i size) const {
    const Vec3i toward = scene_to_model() * Vec3i{1, 1, 1};
    Vec3i corner;
    for (int a = 0; a < 3; ++a) corner[a] = cell[a] - (toward[a] < 0 ? size[a] - 1 - size[a] / 2 : size[a] / 2);
    const int axis = axis_of(normal);
    const bool rises = (normal[axis] > 0) == grows_outward();
    corner[axis] = rises ? cell[axis] : cell[axis] - size[axis] + 1;
    return corner;
}

Vec3i Brushwork::stamp_size(Vec3i normal) const { return turned_size(unturned_size(), stamp_turn(normal)); }

// Copies made during one drag sit edge to edge.
Vec3i Brushwork::stamp_anchor(const BrushStroke& s, const Ray& local) const {
    const Vec3i size = stamp_size(s.normal), from_start = plane_cell(s.start, s.normal, local) - s.start;
    Vec3i anchor = s.start;
    for (int a = 0; a < 3; ++a) anchor[a] += static_cast<int>(std::lround(static_cast<float>(from_start[a]) / static_cast<float>(size[a]))) * size[a];
    return anchor;
}

// Scripts see the scene's axes, whichever way the object is turned.
VoxelModel Brushwork::script_result(const VoxelModel& seen, const VoxelModel* marks, int runs) const {
    if (!brush_.script) throw InvalidArgument("choose a script first");
    const ScriptInputs inputs{brush_.color, frame_, brush_.script_values, runs};
    const std::optional<VoxelModel> meant = marks ? std::optional(transformed(*marks, placed_.transform.rotation)) : std::nullopt;
    return run_script(*brush_.script, seen, meant ? &*meant : nullptr, inputs);
}
VoxelModel Brushwork::scripted(const VoxelModel& m, const VoxelModel* marks, int runs) const {
    return transformed(script_result(transformed(m, placed_.transform.rotation), marks, runs), scene_to_model());
}

Print Brushwork::inked(Boxes boxes, Vec3i normal) const {
    const bool with_stamp = brush_.fill == Fill::Stamp && (brush_.action == Action::Add || brush_.action == Action::Paint);
    if (!with_stamp) return colored(std::move(boxes), brush_.color);
    VoxelModel tile = stamp(stamp_turn(normal));
    // Copies are counted from the origin of the scene, so they still line up once the object has grown.
    const auto cell_at = [&](Vec3i scene_cell) { return model_cell(placed_, base_.size(), scene_cell); };
    const Vec3i corner = min(cell_at({}), cell_at(turned_size(tile.size(), placed_.transform.rotation) - Vec3i{1, 1, 1}));
    return {std::move(boxes), std::move(tile), corner};
}

Print Brushwork::stamped(Vec3i anchor, Vec3i normal) const {
    VoxelModel copy = stamp(stamp_turn(normal));
    const Vec3i corner = stamp_corner(anchor, normal, copy.size());
    const auto drawn = content_bounds(copy);
    return {drawn ? Boxes{moved(*drawn, corner)} : Boxes{}, std::move(copy), corner};
}

// Trails build on the result so far. Shapes start over.
Patch Brushwork::brushed(BrushStroke& s, std::vector<Print> originals) const {
    const Vec3i size = s.base->size();
    std::vector<Print> prints;
    for (Print& p : originals)
        for (Print& image : with_mirrors(std::move(p), size, mirror_axes())) prints.push_back(std::move(image));
    const bool adds = leaves_trail(s.tool) && s.result;
    Patch onto = adds ? *s.result : Patch{{}, *s.base};
    switch (brush_.action) {
        case Action::Add:
            if (const auto reach = bounds_of(prints); reach && grows_ && touches(*reach, s.room)) onto = with_room(std::move(onto), overlap(*reach, s.room));
            for (Print& p : prints) p = moved(std::move(p), -onto.origin);
            return {onto.origin, attach(onto.voxels, prints)};
        case Action::Erase: return {{}, erase(onto.voxels, prints)};
        case Action::Paint: return {{}, paint(onto.voxels, prints)};
        case Action::Script: {
            s.marks = marked(adds ? *s.marks : VoxelModel(size), prints);
            if (!s.seen) s.seen = transformed(*s.base, s.placed.transform.rotation);
            const VoxelModel changed = script_result(*s.seen, &*s.marks, 1);
            // Only the marked cells are turned back, since the object can be much larger.
            Patch next{{}, *s.base};
            const Vec3i low = world_box(s.placed, size, s.base->box()).lo;
            for_each_voxel(*s.marks, [&](Vec3i p, uint8_t) { next.voxels.set(p, changed.at(world_cell(s.placed, size, p) - low)); });
            return next;
        }
    }
    throw InvalidArgument("unknown brush action");
}

std::vector<Print> Brushwork::prints_at(std::span<const Vec3i> places, const BrushStroke& s) const {
    std::vector<Print> out;
    if (s.tool == Tool::Stamp) {
        for (const Vec3i p : places) out.push_back(stamped(p, s.normal));
        return out;
    }
    Boxes boxes;
    const Boxes one = tip();
    for (const Vec3i p : places)
        for (const Box& b : one) boxes.push_back(moved(b, p));
    out.push_back(inked(std::move(boxes), s.normal));
    return out;
}

Boxes Brushwork::shape(BrushStroke& s, const Ray& local) const {
    const Vec3i clicked = grows_outward() ? s.start - s.normal : s.start, step = grows_outward() ? s.normal : -s.normal;
    switch (s.tool) {
        case Tool::Box: {
            // Corner to corner, and at least as many layers as asked for.
            const int rise = dot(s.end - s.start, step);
            return {box_between(s.start + step * std::min(rise, 0), s.end + step * (std::max(rise, brush_.depth - 1) - rise))};
        }
        case Tool::Line: {
            Boxes out;
            const Boxes one = tip();
            for (const Vec3i cell : line_cells(s.start, s.end))
                for (const Box& b : one) out.push_back(moved(b, cell));
            return out;
        }
        case Tool::Face: {
            if (!s.surface) s.surface = runs_of(face_marks(*s.base, clicked, s.normal));
            if (brush_.action == Action::Paint) return *s.surface;
            const float pulled = distance_along_axis(to_float(s.start) + Vec3f{0.5f, 0.5f, 0.5f}, to_float(step), local);
            const int more = std::clamp(static_cast<int>(std::lround(pulled)), 0, kMaxModelSize - 1);
            Boxes out = grows_outward() ? moved_boxes(*s.surface, step) : *s.surface;
            for (Box& b : out) b = joined(b, moved(b, step * more));
            return out;
        }
        case Tool::Region:
            if (!s.surface) s.surface = runs_of(region_marks(*s.base, clicked));
            return grows_outward() ? moved_boxes(*s.surface, s.normal) : *s.surface;
        default: return {};
    }
}

// Otherwise a box pulled up along a wall would run off over the ground behind it.
bool Brushwork::stays_inside(const BrushStroke& s) const { return s.tool == Tool::Box && s.base->contains(s.start); }

}  // namespace vxl
