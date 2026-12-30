#include "editor.hpp"

#include <algorithm>
#include <cmath>

#include "core/import.hpp"

namespace vxl {
namespace {

int axis_of(Vec3i normal) { return normal.x != 0 ? 0 : (normal.y != 0 ? 1 : 2); }

bool node_exists(const Document& doc, int id) {
    const auto it = doc.nodes.find(id);
    return it != doc.nodes.end() && std::holds_alternative<TransformNode>(it->second);
}

}  // namespace

Editor::Editor(Document doc) : history_(std::move(doc)) { refresh_after_change(); }

void Editor::load(Document doc) {
    history_ = History(std::move(doc));
    draft_.reset();
    stroke_.reset();
    floating_.reset();
    selection_.clear();
    nodes_.clear();
    active_.reset();
    alone_ = false;
    frame_ = 0;
    refresh_after_change();
}

void Editor::refresh_after_change() {
    ++revision_;
    std::erase_if(nodes_, [&](int id) { return !node_exists(document(), id); });
    find_active(active_node());
    follow_selection();
    if (has_selection() && model().size() != selection_size_) clear_selection();
}

// Falls back to the first object when the node is gone.
void Editor::find_active(int node) {
    const int before = active_node();
    others_.clear();
    active_.reset();
    const std::vector<Instance> instances = flatten(document(), frame_);
    if (!instances.empty()) {
        const auto it = std::find_if(instances.begin(), instances.end(), [&](const Instance& i) { return i.node == node; });
        active_ = it == instances.end() ? instances.front() : *it;
        if (!alone_)
            for (const Instance& i : instances)
                if (i.visible && i.node != active_->node) others_.push_back(i);
    }
    if (active_node() != before) clear_selection();
}

void Editor::follow_selection() {
    if (!active_) return;
    if (nodes_.empty()) nodes_ = {active_->node};
    const std::vector<int> leaves = highlighted_leaves();
    if (leaves.empty() || std::find(leaves.begin(), leaves.end(), active_->node) != leaves.end()) return;
    find_active(leaves.back());
}

void Editor::undo() {
    cancel_stroke();
    cancel_draft();
    history_.undo();
    refresh_after_change();
}
void Editor::redo() {
    cancel_stroke();
    cancel_draft();
    history_.redo();
    refresh_after_change();
}

void Editor::set_draft(Document doc) {
    draft_ = std::move(doc);
    refresh_after_change();
}
void Editor::commit_draft() {
    if (!draft_) return;
    history_.commit(std::move(*draft_));
    draft_.reset();
    refresh_after_change();
}
void Editor::cancel_draft() {
    if (!draft_) return;
    draft_.reset();
    refresh_after_change();
}
void Editor::apply(Document doc) {
    set_draft(std::move(doc));
    commit_draft();
}

void Editor::set_frame(int frame) {
    if (frame < 0) throw InvalidArgument("negative frame");
    if (frame == frame_) return;
    frame_ = frame;
    refresh_after_change();
}

void Editor::set_active(int node) {
    find_active(node);
    follow_selection();
    ++revision_;
}

void Editor::set_alone(bool alone) {
    if (alone == alone_) return;
    alone_ = alone;
    set_active(active_node());
}

const VoxelModel& Editor::model() const { return *document().models[static_cast<size_t>(active_model())]; }
void Editor::edit_model(VoxelModel model) { apply(with_model(history_.current(), active_model(), std::move(model))); }

// Selection

Cells Editor::selected_cells() const {
    Cells out;
    if (!has_selection()) return out;
    const VoxelModel& m = model();
    for_each_voxel(m, [&](Vec3i p, uint8_t) {
        if (selection_[m.offset(p)]) out.push_back(p);
    });
    return out;
}

std::optional<WorldBounds> Editor::selection_box() const {
    if (!has_selection()) return std::nullopt;
    const VoxelModel& m = model();
    Vec3i low = m.size(), high{-1, -1, -1};
    for_each_voxel(m, [&](Vec3i p, uint8_t) {
        if (selection_[m.offset(p)]) low = min(low, p), high = max(high, p);
    });
    if (high.x < 0) return std::nullopt;
    const Vec3i a = world_cell(*active_, m.size(), low), b = world_cell(*active_, m.size(), high);
    return WorldBounds{min(a, b), max(a, b) + Vec3i{1, 1, 1}};
}

void Editor::select(std::span<const Vec3i> cells, Combine combine) {
    const VoxelModel& m = model();
    if (combine == Combine::Replace || selection_.empty()) {
        if (combine == Combine::Subtract) return;
        selection_.assign(m.cells().size(), 0);
        selection_size_ = m.size();
    }
    for (const Vec3i p : cells)
        if (m.get(p) != 0) selection_[m.offset(p)] = combine == Combine::Subtract ? 0 : 1;
    if (std::none_of(selection_.begin(), selection_.end(), [](uint8_t v) { return v != 0; })) selection_.clear();
    floating_.reset();
    ++revision_;
}

void Editor::select_all() { select(box_cells({}, model().size() - Vec3i{1, 1, 1}), Combine::Replace); }

void Editor::clear_selection() {
    floating_.reset();
    if (selection_.empty()) return;
    selection_.clear();
    ++revision_;
}

void Editor::select_area(const CameraFrame& view, const ScreenArea& a, Combine combine) {
    const float x0 = std::min(a.x0, a.x1), x1 = std::max(a.x0, a.x1), y0 = std::min(a.y0, a.y1), y1 = std::max(a.y0, a.y1);
    if (!active_) return;
    Cells cells;
    const Vec3i size = model().size();
    for_each_voxel(model(), [&](Vec3i p, uint8_t) {
        const ScreenPoint s = project(view, to_float(world_cell(*active_, size, p)) + Vec3f{0.5f, 0.5f, 0.5f});
        if (s.in_front && s.x >= x0 && s.x <= x1 && s.y >= y0 && s.y <= y1) cells.push_back(p);
    });
    if (cells.empty() && combine == Combine::Replace) clear_selection();
    else select(cells, combine);
}

// Lifts the selection off the model, so repeated moves do not eat the voxels they pass over.
void Editor::float_selection() {
    const ModelPtr current = document().models[static_cast<size_t>(active_model())];
    if (floating_ && floating_->result == current) return;
    const Cells cells = selected_cells();
    auto patch = copy_cells(*current, cells);
    if (!patch) {
        floating_.reset();
        return;
    }
    floating_ = Floating{current, erase(*current, cells), std::move(*patch)};
}

void Editor::nudge(Vec3i scene_delta) {
    const Vec3i delta = scene_to_model() * scene_delta;
    if (!has_selection()) {
        edit_model(shifted_wrapping(model(), delta));
        return;
    }
    float_selection();
    if (!floating_) return;
    Floating moved = *floating_;
    moved.patch.origin = moved.patch.origin + delta;
    edit_model(pasted(moved.background, moved.patch));
    Cells cells;
    for_each_voxel(moved.patch.voxels, [&](Vec3i p, uint8_t) { cells.push_back(p + moved.patch.origin); });
    selection_.clear();
    select(cells, Combine::Replace);
    moved.result = document().models[static_cast<size_t>(active_model())];
    floating_ = std::move(moved);
}

void Editor::delete_selected() {
    if (!has_selection()) return;
    edit_model(erase(model(), selected_cells()));
    clear_selection();
}

void Editor::recolor_selected() {
    if (has_selection()) edit_model(paint(model(), selected_cells(), brush.color));
}

void Editor::copy() {
    if (auto patch = copy_cells(model(), selected_cells())) clipboard_ = std::move(patch);
}
void Editor::cut() {
    copy();
    delete_selected();
}

void Editor::paste() {
    if (!clipboard_) return;
    const VoxelModel background = model();
    edit_model(pasted(background, *clipboard_));
    Cells cells;
    for_each_voxel(clipboard_->voxels, [&](Vec3i p, uint8_t) { cells.push_back(p + clipboard_->origin); });
    select(cells, Combine::Replace);
    floating_ = Floating{document().models[static_cast<size_t>(active_model())], background, *clipboard_};
}

// Sizes

Vec3i Editor::size() const {
    const Vec3i s = active_->transform.rotation * model().size();
    return max(s, -s);
}

// The model's own cell in the corner that is lowest along every scene axis.
Vec3i Editor::low_corner(Vec3i model_size) const {
    const Vec3i toward = scene_to_model() * Vec3i{1, 1, 1};
    Vec3i corner;
    for (int a = 0; a < 3; ++a) corner[a] = toward[a] < 0 ? model_size[a] - 1 : 0;
    return corner;
}

void Editor::replace_model(VoxelModel next, Vec3i old_cell, Vec3i new_cell) { apply(with_resized_model(history_.current(), active_model(), std::move(next), old_cell, new_cell)); }

// Edits the voxels the way the scene shows them, and keeps the lowest corner in place.
void Editor::edit_as_seen(const std::function<VoxelModel(const VoxelModel&)>& edit) {
    const Rotation& turn = active_->transform.rotation;
    VoxelModel next = turn == Rotation{} ? edit(model()) : transformed(edit(transformed(model(), turn)), scene_to_model());
    const Vec3i before = low_corner(model().size()), after = low_corner(next.size());
    replace_model(std::move(next), before, after);
}
void Editor::resize(Vec3i size) {
    edit_as_seen([&](const VoxelModel& m) { return resized(m, size, {}); });
}
void Editor::stretch(Vec3i size) {
    edit_as_seen([&](const VoxelModel& m) { return scaled(m, size); });
}
void Editor::repeat(Vec3i counts) {
    edit_as_seen([&](const VoxelModel& m) { return repeated(m, counts); });
}
void Editor::upscale(int factor) {
    edit_as_seen([&](const VoxelModel& m) { return upscaled(m, factor); });
}
void Editor::fit() {
    if (const auto content = content_bounds(model())) replace_model(fitted(model()), content->lo, {});
}

void Editor::take_pattern() {
    if (!content_bounds(model())) throw InvalidArgument("the object is empty");
    const auto patch = has_selection() ? copy_cells(model(), selected_cells()) : std::nullopt;
    brush.pattern = std::make_shared<VoxelModel>(transformed(patch ? patch->voxels : fitted(model()), active_->transform.rotation));
}

void Editor::run_script_on_model() { edit_model(scripted(model(), selection_, frame_)); }

void Editor::run_script_on_frames(int frames) {
    if (frames < 1 || frames > 240) throw InvalidArgument("frames must be 1 to 240");
    if (!active_) throw InvalidArgument("there is no object to animate");
    script_inputs(0);
    const int node = active_->node;
    const VoxelModel base = model();
    Document doc = history_.current();
    for (int f = 0; f < frames; ++f) {
        doc = with_model_key(doc, node, f);
        const std::vector<Instance> instances = flatten(doc, f);
        const auto it = std::find_if(instances.begin(), instances.end(), [&](const Instance& i) { return i.node == node; });
        if (it == instances.end()) throw SceneError("the object is gone");
        doc = with_model(doc, it->model, scripted(base, selection_, f));
    }
    apply(std::move(doc));
}

// Strokes

Editor::Aim Editor::aim(const VoxelModel& m, const Ray& ray) const {
    const bool editable = active_ && active_->visible, builds = editable && is_brush(brush.tool) && grows_outward();
    Aim best;
    if (editable) {
        const Ray local = to_model(ray);
        best.hit = raycast(m, local);
        if (!best.hit && builds) {
            best.hit = raycast_far_wall(m.size(), local);
            // A wall hit is already the cell to fill. Step back so it reads like a hit on a voxel behind it.
            if (best.hit) best.hit->cell = best.hit->cell - best.hit->normal;
        }
    }
    const auto near = pick_instance(document(), others_, ray);
    // The margin lets a floor win over a surface it rests on.
    if (!near || (best.hit && best.hit->distance <= near->voxel.distance + 1e-3f)) return best;
    if (builds) {
        const Instance& i = near->instance;
        const Vec3i cell = world_cell(i, document().models[static_cast<size_t>(i.model)]->size(), near->voxel.cell);
        const VoxelHit surface{model_cell(*active_, m.size(), cell), scene_to_model() * (i.transform.rotation * near->voxel.normal), near->voxel.distance};
        if (m.contains(surface.cell + surface.normal)) return {surface, std::nullopt};
    }
    return {std::nullopt, near->instance.node};
}

std::optional<int> Editor::object_under(const Ray& ray) const { return aim(model(), ray).other; }

std::optional<InstanceHit> Editor::pick(const Ray& ray) const {
    std::vector<Instance> all = others_;
    if (active_) all.push_back(*active_);
    return pick_instance(document(), all, ray);
}

std::optional<uint8_t> Editor::color_at(const Ray& ray) const {
    const auto hit = pick(ray);
    if (!hit) return std::nullopt;
    return document().models[static_cast<size_t>(hit->instance.model)]->at(hit->voxel.cell);
}

bool Editor::grows_outward() const { return brush.action == Action::Attach || (brush.action == Action::Script && brush.tool != Tool::Region); }

Vec3i Editor::brush_cell(const VoxelHit& hit) const { return grows_outward() ? hit.cell + hit.normal : hit.cell; }

Vec3i Editor::plane_cell(Vec3i through, Vec3i normal, const Ray& local) const {
    const int axis = axis_of(normal);
    if (std::abs(local.direction[axis]) < 1e-4f) return through;
    const float t = (static_cast<float>(through[axis]) + 0.5f - local.origin[axis]) / local.direction[axis];
    if (t < 0.0f) return through;
    Vec3i cell = clamp(floor_to_int(local.origin + local.direction * t), Vec3i{}, model().size() - Vec3i{1, 1, 1});
    cell[axis] = through[axis];
    return cell;
}

// Even sizes are off center, so turn them with the object.
Cells Editor::stamp() const {
    Cells cells = brush.ball ? ball_cells({}, brush.size) : cube_cells({}, brush.size);
    const Rotation turn = scene_to_model();
    for (Vec3i& c : cells) c = turn * c;
    return cells;
}

// The scene axes, as axes of the model.
std::array<bool, 3> Editor::mirror_axes() const {
    std::array<bool, 3> out{};
    for (size_t a = 0; a < 3; ++a) out[static_cast<size_t>(axis_of(active_->transform.rotation.rows[a]))] = brush.mirror[a];
    return out;
}

Vec3i Editor::pattern_size() const {
    if (brush.stamp_kind == StampKind::Flat) return {brush.flat.size, brush.flat.size, brush.flat.depth};
    if (!brush.pattern) throw InvalidArgument("choose a pattern first");
    return brush.pattern->size();
}

// From the pattern to the model, for the side it is placed on.
Rotation Editor::pattern_turn(Vec3i normal) const {
    const Vec3i side = active_->transform.rotation * normal;
    if (brush.stamp_kind == StampKind::Flat) return scene_to_model() * turn_onto_face(side);
    return brush.turn_stamp && brush.tool == Tool::Stamp ? scene_to_model() * turn_from_up(side) : scene_to_model();
}

VoxelModel Editor::pattern(const Rotation& turn) const {
    if (brush.stamp_kind == StampKind::Flat) return transformed(stamp_model(brush.flat, brush.color), turn);
    if (!brush.pattern) throw InvalidArgument("choose a pattern first");
    return transformed(*brush.pattern, turn);
}

// Lowest cell of a copy that stands on the clicked face, or sinks into it when erasing or painting.
Vec3i Editor::stamp_corner(Vec3i cell, Vec3i normal, Vec3i size) const {
    const Vec3i toward = scene_to_model() * Vec3i{1, 1, 1};
    Vec3i corner;
    for (int a = 0; a < 3; ++a) corner[a] = cell[a] - (toward[a] < 0 ? size[a] - 1 - size[a] / 2 : size[a] / 2);
    const int axis = axis_of(normal);
    const bool rises = (normal[axis] > 0) == grows_outward();
    corner[axis] = rises ? cell[axis] : cell[axis] - size[axis] + 1;
    return corner;
}

// Copies made during one drag sit edge to edge.
Cells Editor::stamp_anchors(const Stroke& s, const Ray& local) const {
    const Vec3i turned = pattern_turn(s.normal) * pattern_size(), size = max(turned, -turned), moved = plane_cell(s.start, s.normal, local) - s.start;
    Vec3i anchor = s.start;
    for (int a = 0; a < 3; ++a) anchor[a] += static_cast<int>(std::lround(static_cast<float>(moved[a]) / static_cast<float>(size[a]))) * size[a];
    Cells anchors = s.cells;
    if (std::find(anchors.begin(), anchors.end(), anchor) == anchors.end()) anchors.push_back(anchor);
    return anchors;
}

ScriptInputs Editor::script_inputs(int frame) const {
    if (!brush.script) throw InvalidArgument("choose a script first");
    return {brush.color, frame, brush.script_values};
}

// Scripts see the scene's axes, whichever way the object is turned.
VoxelModel Editor::scripted(const VoxelModel& m, const std::vector<uint8_t>& mask, int frame) const {
    const ScriptInputs inputs = script_inputs(frame);
    const Rotation& turn = active_->transform.rotation;
    if (turn == Rotation{}) return run_script(*brush.script, m, mask, inputs);
    std::vector<uint8_t> turned_mask;
    if (!mask.empty()) {
        VoxelModel marks(m.size());
        std::copy(mask.begin(), mask.end(), marks.cells().begin());
        const VoxelModel turned = transformed(marks, turn);
        turned_mask.assign(turned.cells().begin(), turned.cells().end());
    }
    return transformed(run_script(*brush.script, transformed(m, turn), turned_mask, inputs), scene_to_model());
}

VoxelModel Editor::brushed(const Stroke& s) const {
    const VoxelModel& m = s.base;
    Cells cells = s.cells;
    std::vector<uint8_t> colors{brush.color};
    if (brush.tool == Tool::Stamp) {
        const VoxelModel copy = pattern(pattern_turn(s.normal));
        cells.clear();
        colors.clear();
        for (const Vec3i anchor : s.cells) {
            const Vec3i corner = stamp_corner(anchor, s.normal, copy.size());
            for_each_voxel(copy, [&](Vec3i p, uint8_t c) {
                cells.push_back(p + corner);
                colors.push_back(c);
            });
        }
    } else if (brush.fill == Fill::Pattern && (brush.action == Action::Attach || brush.action == Action::Paint)) {
        const VoxelModel tile = pattern(pattern_turn(s.normal));
        colors.clear();
        for (const Vec3i p : cells) colors.push_back(tiled_color(tile, p));
    }
    const Cells all = mirror_cells(cells, m.size(), mirror_axes());
    switch (brush.action) {
        case Action::Attach: return attach(m, all, colors);
        case Action::Erase: return erase(m, all);
        case Action::Paint: return paint(m, all, colors);
        case Action::Script: {
            std::vector<uint8_t> mask(m.cells().size());
            for (const Vec3i p : all)
                if (m.contains(p)) mask[m.offset(p)] = 1;
            return scripted(m, mask, frame_);
        }
    }
    throw InvalidArgument("unknown brush action");
}

Cells Editor::shape_cells(const Stroke& s, const Ray& ray) const {
    const Ray local = to_model(ray);
    switch (brush.tool) {
        case Tool::Pen: {
            Cells cells = s.cells;
            if (const auto hit = aim(s.base, ray).hit) {
                const Cells dab = offset_cells(stamp(), brush_cell(*hit));
                cells.insert(cells.end(), dab.begin(), dab.end());
            }
            return cells;
        }
        case Tool::Box: {
            // Corner to corner, and at least as many layers as asked for.
            const Vec3i deeper = grows_outward() ? s.normal : -s.normal;
            const int rise = dot(s.end - s.start, deeper);
            return box_cells(s.start + deeper * std::min(rise, 0), s.end + deeper * (std::max(rise, brush.depth - 1) - rise));
        }
        case Tool::Line: return stamp_along(line_cells(s.start, s.end), stamp());
        case Tool::Face: {
            const Vec3i surface = grows_outward() ? s.start - s.normal : s.start;
            const Cells face = face_cells(s.base, surface, s.normal);
            if (brush.action == Action::Paint) return face;
            const Vec3i step = grows_outward() ? s.normal : -s.normal;
            const float pulled = distance_along_axis(to_float(s.start) + Vec3f{0.5f, 0.5f, 0.5f}, to_float(step), local);
            const int layers = std::clamp(1 + static_cast<int>(std::lround(pulled)), 1, kMaxModelSize);
            Cells cells;
            for (int i = 0; i < layers; ++i) {
                const Cells layer = offset_cells(face, step * (grows_outward() ? i + 1 : i));
                cells.insert(cells.end(), layer.begin(), layer.end());
            }
            return cells;
        }
        case Tool::Region: {
            const Vec3i surface = grows_outward() ? s.start - s.normal : s.start;
            const Cells region = region_cells(s.base, surface);
            return grows_outward() ? offset_cells(region, s.normal) : region;
        }
        case Tool::Stamp: return stamp_anchors(s, local);
        default: return {};
    }
}

void Editor::begin_stroke(const Ray& ray) {
    cancel_stroke();
    if (!active_ || !active_->visible) return;
    const VoxelModel& m = model();
    if (brush.tool == Tool::Move) {
        const auto hit = raycast(m, to_model(ray));
        if (!hit) return;
        if (!has_selection()) select_all();
        float_selection();
        if (floating_) stroke_ = Stroke{m, hit->cell, hit->normal, hit->cell, hit->normal};
        return;
    }
    const auto hit = aim(m, ray).hit;
    if (!hit) return;
    floating_.reset();
    stroke_ = Stroke{m, brush_cell(*hit), hit->normal, brush_cell(*hit), hit->normal};
    continue_stroke(ray);
}

std::vector<uint8_t> Editor::floating_mask(Vec3i delta) const {
    std::vector<uint8_t> mask(model().cells().size());
    const Vec3i origin = floating_->patch.origin + delta;
    for_each_voxel(floating_->patch.voxels, [&](Vec3i p, uint8_t) {
        if (model().contains(p + origin)) mask[model().offset(p + origin)] = 1;
    });
    return mask;
}

void Editor::continue_stroke(const Ray& ray) {
    if (!stroke_) return;
    if (brush.tool == Tool::Move) {
        const Vec3i delta = plane_cell(stroke_->start, stroke_->normal, to_model(ray)) - stroke_->start;
        if (delta == stroke_->moved) return;
        stroke_->moved = delta;
        Patch patch = floating_->patch;
        patch.origin = patch.origin + delta;
        set_draft(with_model(history_.current(), active_model(), pasted(floating_->background, patch)));
        selection_ = floating_mask(delta);
        return;
    }
    if (brush.tool == Tool::Box || brush.tool == Tool::Line) {
        // Off the object, the end slides on along the surface it was on.
        if (const auto hit = aim(stroke_->base, ray).hit) stroke_->end = brush_cell(*hit), stroke_->end_normal = hit->normal;
        else stroke_->end = plane_cell(stroke_->end, stroke_->end_normal, to_model(ray));
    }
    Cells cells = shape_cells(*stroke_, ray);
    if (brush.tool == Tool::Pen) {
        // Dabs repeat while the pointer rests, so keep the list free of duplicates.
        const auto key = [](Vec3i p) { return std::array{p.z, p.y, p.x}; };
        std::sort(cells.begin(), cells.end(), [&](Vec3i a, Vec3i b) { return key(a) < key(b); });
        cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
    }
    if (cells == stroke_->cells && draft_) return;
    stroke_->cells = std::move(cells);
    set_draft(with_model(history_.current(), active_model(), brushed(*stroke_)));
}

void Editor::end_stroke() {
    if (!stroke_) return;
    const bool moving = brush.tool == Tool::Move;
    const Vec3i delta = stroke_->moved;
    const bool changed = draft_ && !(model() == stroke_->base);
    stroke_.reset();
    if (!changed) {
        cancel_draft();
        return;
    }
    commit_draft();
    if (moving && floating_) {
        floating_->patch.origin = floating_->patch.origin + delta;
        floating_->result = document().models[static_cast<size_t>(active_model())];
    }
}

void Editor::cancel_stroke() {
    if (!stroke_) return;
    stroke_.reset();
    cancel_draft();
    if (brush.tool == Tool::Move) selection_ = floating_mask({});
}

Cells Editor::hover_cells(const Ray& ray) const {
    if (!active_ || !active_->visible || stroke_ || brush.tool == Tool::SelectArea || brush.tool == Tool::Stamp || brush.tool == Tool::Object) return {};
    if (brush.tool == Tool::PickColor) {
        const auto hit = pick(ray);
        return hit ? Cells{world_cell(hit->instance, document().models[static_cast<size_t>(hit->instance.model)]->size(), hit->voxel.cell)} : Cells{};
    }
    const VoxelModel& m = model();
    const auto hit = aim(m, ray).hit;
    if (!hit) return {};
    Cells cells{is_brush(brush.tool) ? brush_cell(*hit) : hit->cell};
    if (brush.tool == Tool::Pen || brush.tool == Tool::Line) cells = mirror_cells(offset_cells(stamp(), cells.front()), m.size(), mirror_axes());
    for (Vec3i& c : cells) c = world_cell(*active_, m.size(), c);
    return cells;
}

std::optional<Bounds> Editor::stamp_bounds(const Ray& ray) const {
    if (stroke_ || brush.tool != Tool::Stamp || (brush.stamp_kind == StampKind::Solid && !brush.pattern)) return std::nullopt;
    const auto hit = aim(model(), ray).hit;
    if (!hit) return std::nullopt;
    const Vec3i turned = pattern_turn(hit->normal) * pattern_size(), size = max(turned, -turned);
    const Vec3i corner = stamp_corner(brush_cell(*hit), hit->normal, size);
    const Vec3i a = world_cell(*active_, model().size(), corner), b = world_cell(*active_, model().size(), corner + size - Vec3i{1, 1, 1});
    return Bounds{min(a, b), max(a, b)};
}

Editor::Footprint Editor::stamp_footprint(const Ray& ray) const {
    const auto box = brush.stamp_kind == StampKind::Flat ? stamp_bounds(ray) : std::nullopt;
    if (!box) return {};
    const Vec3i normal = active_->transform.rotation * aim(model(), ray).hit->normal;
    const int axis = axis_of(normal);
    const VoxelModel drawing = transformed(stamp_model(brush.flat, brush.color), turn_onto_face(normal));
    Footprint out{{}, normal};
    for_each_voxel(drawing, [&](Vec3i p, uint8_t) {
        if (p[axis] == (normal[axis] > 0 ? drawing.size()[axis] - 1 : 0)) out.cells.push_back(p + box->lo);
    });
    return out;
}

// Objects

void Editor::select_node(int node, bool extend) {
    if (!extend) nodes_.clear();
    const auto it = std::find(nodes_.begin(), nodes_.end(), node);
    if (it == nodes_.end()) nodes_.push_back(node);
    else nodes_.erase(it);
    follow_selection();
    ++revision_;
}
void Editor::set_selected_nodes(std::vector<int> nodes) {
    nodes_ = std::move(nodes);
    follow_selection();
    ++revision_;
}

std::vector<int> Editor::highlighted_leaves() const {
    std::vector<int> out;
    for (const int n : nodes_) {
        const std::vector<int> leaves = leaf_nodes(document(), n);
        out.insert(out.end(), leaves.begin(), leaves.end());
    }
    return out;
}

std::optional<WorldBounds> Editor::selected_bounds() const {
    const std::vector<int> leaves = highlighted_leaves();
    std::optional<WorldBounds> out;
    for (const Instance& i : flatten(document(), frame_)) {
        if (std::find(leaves.begin(), leaves.end(), i.node) == leaves.end()) continue;
        const WorldBounds b = instance_bounds(document(), i);
        out = out ? WorldBounds{min(out->lo, b.lo), max(out->hi, b.hi)} : b;
    }
    return out;
}

void Editor::draft_move_nodes(Vec3i delta) {
    Document doc = history_.current();
    for (const int n : nodes_) doc = moved_node(doc, n, frame_, delta);
    set_draft(std::move(doc));
}
void Editor::move_nodes(Vec3i delta) {
    if (nodes_.empty()) return;
    draft_move_nodes(delta);
    commit_draft();
}

void Editor::turn_nodes(const Rotation& turn) {
    if (nodes_.empty()) return;
    const Transform first = compose(parent_transform(document(), nodes_.front(), frame_), key_at(transform_node(document(), nodes_.front()), frame_).transform);
    Document doc = history_.current();
    for (const int n : nodes_) doc = turned_node(doc, n, frame_, turn, first.translation);
    apply(std::move(doc));
}

void Editor::duplicate_nodes(bool linked) {
    const auto bounds = selected_bounds();
    if (!bounds) return;
    const Vec3i offset{bounds->hi.x - bounds->lo.x, 0, 0};
    Document doc = history_.current();
    std::vector<int> copies;
    for (const int n : nodes_) {
        Added r = linked ? duplicate_linked(doc, n, {}) : duplicate_unique(doc, n, {});
        doc = moved_node(r.doc, r.node, frame_, offset);
        copies.push_back(r.node);
    }
    apply(std::move(doc));
    set_selected_nodes(std::move(copies));
}

void Editor::delete_nodes() {
    if (nodes_.empty()) return;
    apply(remove_nodes(history_.current(), nodes_));
}

void Editor::group_selected() {
    if (nodes_.empty()) return;
    Added r = group_nodes(history_.current(), nodes_);
    apply(std::move(r.doc));
    set_selected_nodes({r.node});
}

void Editor::ungroup_selected() {
    Document doc = history_.current();
    std::vector<int> freed;
    for (const int n : nodes_) {
        const auto* group = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, n).child));
        if (!group) continue;
        freed.insert(freed.end(), group->children.begin(), group->children.end());
        doc = ungroup(doc, n);
    }
    if (freed.empty()) return;
    apply(std::move(doc));
    set_selected_nodes(std::move(freed));
}

// Beside the selection, on the same ground, in the first free place along x.
void Editor::add_model(Vec3i size) {
    const Document& doc = history_.current();
    Vec3i low{-size.x / 2, -size.y / 2, 0};
    if (const auto bounds = selected_bounds()) low = {bounds->hi.x, (bounds->lo.y + bounds->hi.y - size.y) / 2, bounds->lo.z};
    std::vector<WorldBounds> taken;
    for (const Instance& i : flatten(doc, frame_)) taken.push_back(instance_bounds(doc, i));
    std::sort(taken.begin(), taken.end(), [](const WorldBounds& a, const WorldBounds& b) { return a.lo.x < b.lo.x; });
    for (const WorldBounds& b : taken) {
        const Vec3i high = low + size;
        const bool apart = low.x >= b.hi.x || high.x <= b.lo.x || low.y >= b.hi.y || high.y <= b.lo.y || low.z >= b.hi.z || high.z <= b.lo.z;
        if (!apart) low.x = b.hi.x;
    }
    Added r = add_instance(doc, VoxelModel(size), low + size / 2);
    apply(std::move(r.doc));
    set_selected_nodes({r.node});
}

void Editor::align_selected(int axis, Edge edge) {
    if (!nodes_.empty()) apply(aligned_nodes(history_.current(), nodes_, frame_, axis, edge));
}
void Editor::ground_selected() {
    if (!nodes_.empty()) apply(grounded_nodes(history_.current(), nodes_, frame_));
}
void Editor::merge_selected() {
    if (nodes_.empty()) return;
    Added r = merge_nodes(history_.current(), nodes_, frame_);
    apply(std::move(r.doc));
    set_selected_nodes({r.node});
}

void Editor::add_scene(const Document& other, const std::string& name) {
    const Document& doc = history_.current();
    const bool empty = std::none_of(doc.models.begin(), doc.models.end(), [](const ModelPtr& m) { return content_bounds(*m).has_value(); });
    if (empty) {
        Document next = other;
        next.render_objects = doc.render_objects;
        apply(std::move(next));
        set_selected_nodes({});
        return;
    }
    apply(with_scene(doc, other, name));
    const auto& root = std::get<GroupNode>(document().nodes.at(transform_node(document(), kRootNode).child));
    set_selected_nodes({root.children.back()});
}

}  // namespace vxl
