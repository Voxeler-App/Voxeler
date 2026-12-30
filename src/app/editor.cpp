#include "editor.hpp"

#include <algorithm>
#include <cmath>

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
    active_node_ = -1;
    frame_ = 0;
    refresh_after_change();
}

void Editor::refresh_after_change() {
    ++revision_;
    const Document& doc = document();
    std::erase_if(nodes_, [&](int id) { return !node_exists(doc, id); });
    const std::vector<Instance> instances = flatten(doc, frame_);
    if (std::none_of(instances.begin(), instances.end(), [&](const Instance& i) { return i.node == active_node_; })) {
        active_node_ = instances.empty() ? -1 : instances.front().node;
        clear_selection();
    }
    if (has_selection() && model().size() != selection_size_) clear_selection();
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

void Editor::open_node(int node) {
    const std::vector<int> leaves = leaf_nodes(document(), node);
    if (leaves.empty()) return;
    active_node_ = leaves.front();
    clear_selection();
    ++revision_;
}

int Editor::active_model() const {
    for (const Instance& i : flatten(document(), frame_))
        if (i.node == active_node_) return i.model;
    return 0;
}
const VoxelModel& Editor::model() const { return *document().models[static_cast<size_t>(active_model())]; }
void Editor::edit_model(VoxelModel model) { apply(with_model(history_.current(), active_model(), std::move(model))); }

// Selection

Cells Editor::selected_cells() const {
    Cells out;
    if (!has_selection()) return out;
    for_each_voxel(model(), [&](Vec3i p, uint8_t) {
        if (selection_[model().offset(p)]) out.push_back(p);
    });
    return out;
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
    Cells cells;
    for_each_voxel(model(), [&](Vec3i p, uint8_t) {
        const ScreenPoint s = project(view, to_float(p) + Vec3f{0.5f, 0.5f, 0.5f});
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

void Editor::nudge(Vec3i delta) {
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

void Editor::turn_model(const Rotation& turn) {
    clear_selection();
    edit_model(transformed(model(), turn));
}

// Strokes

std::optional<VoxelHit> Editor::target(const VoxelModel& m, const Ray& ray) const {
    if (auto hit = raycast(m, ray)) return hit;
    if (brush.action != Action::Attach) return std::nullopt;
    auto wall = raycast_far_wall(m.size(), ray);
    // A wall hit is already the cell to fill. Step back so it reads like a hit on a voxel behind it.
    if (wall) wall->cell = wall->cell - wall->normal;
    return wall;
}

Vec3i Editor::brush_cell(const VoxelHit& hit) const { return brush.action == Action::Attach ? hit.cell + hit.normal : hit.cell; }

Vec3i Editor::plane_cell(const Stroke& s, const Ray& ray) const {
    const int axis = axis_of(s.normal);
    if (std::abs(ray.direction[axis]) < 1e-4f) return s.start;
    const float t = (static_cast<float>(s.start[axis]) + 0.5f - ray.origin[axis]) / ray.direction[axis];
    if (t < 0.0f) return s.start;
    Vec3i cell = clamp(floor_to_int(ray.origin + ray.direction * t), Vec3i{}, s.base.size() - Vec3i{1, 1, 1});
    cell[axis] = s.start[axis];
    return cell;
}

Cells Editor::stamp() const { return brush.ball ? ball_cells({}, brush.size) : cube_cells({}, brush.size); }

VoxelModel Editor::brushed(const VoxelModel& m, std::span<const Vec3i> cells) const {
    const Cells all = mirror_cells(cells, m.size(), brush.mirror);
    switch (brush.action) {
        case Action::Attach: return attach(m, all, brush.color);
        case Action::Erase: return erase(m, all);
        case Action::Paint: return paint(m, all, brush.color);
    }
    throw InvalidArgument("unknown brush action");
}

Cells Editor::shape_cells(const Stroke& s, const Ray& ray) const {
    switch (brush.tool) {
        case Tool::Pen: {
            Cells cells = s.cells;
            if (const auto hit = target(s.base, ray)) {
                const Cells dab = offset_cells(stamp(), brush_cell(*hit));
                cells.insert(cells.end(), dab.begin(), dab.end());
            }
            return cells;
        }
        case Tool::Box: {
            const Vec3i inward = brush.action == Action::Attach ? s.normal : -s.normal;
            return box_cells(s.start, plane_cell(s, ray) + inward * (brush.depth - 1));
        }
        case Tool::Line: {
            const auto hit = target(s.base, ray);
            return stamp_along(line_cells(s.start, hit ? brush_cell(*hit) : plane_cell(s, ray)), stamp());
        }
        case Tool::Face: {
            const Vec3i surface = brush.action == Action::Attach ? s.start - s.normal : s.start;
            const Cells face = face_cells(s.base, surface, s.normal);
            if (brush.action == Action::Paint) return face;
            const Vec3i step = brush.action == Action::Attach ? s.normal : -s.normal;
            const float pulled = distance_along_axis(to_float(s.start) + Vec3f{0.5f, 0.5f, 0.5f}, to_float(step), ray);
            const int layers = std::clamp(1 + static_cast<int>(std::lround(pulled)), 1, kMaxModelSize);
            Cells cells;
            for (int i = 0; i < layers; ++i) {
                const Cells layer = offset_cells(face, step * (brush.action == Action::Attach ? i + 1 : i));
                cells.insert(cells.end(), layer.begin(), layer.end());
            }
            return cells;
        }
        case Tool::Region: {
            const Vec3i surface = brush.action == Action::Attach ? s.start - s.normal : s.start;
            const Cells region = region_cells(s.base, surface);
            return brush.action == Action::Attach ? offset_cells(region, s.normal) : region;
        }
        default: return {};
    }
}

void Editor::begin_stroke(const Ray& ray) {
    cancel_stroke();
    if (active_node_ < 0) return;
    const VoxelModel& m = model();
    if (brush.tool == Tool::PickColor) {
        if (const auto hit = raycast(m, ray)) brush.color = m.at(hit->cell);
        return;
    }
    if (brush.tool == Tool::Move) {
        const auto hit = raycast(m, ray);
        if (!hit) return;
        if (!has_selection()) select_all();
        float_selection();
        if (floating_) stroke_ = Stroke{m, hit->cell, hit->normal, {}, {}};
        return;
    }
    const auto hit = target(m, ray);
    if (!hit) return;
    floating_.reset();
    stroke_ = Stroke{m, brush_cell(*hit), hit->normal, {}, {}};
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
        const Vec3i delta = plane_cell(*stroke_, ray) - stroke_->start;
        if (delta == stroke_->moved) return;
        stroke_->moved = delta;
        Patch patch = floating_->patch;
        patch.origin = patch.origin + delta;
        set_draft(with_model(history_.current(), active_model(), pasted(floating_->background, patch)));
        selection_ = floating_mask(delta);
        return;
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
    set_draft(with_model(history_.current(), active_model(), brushed(stroke_->base, stroke_->cells)));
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
    if (active_node_ < 0 || stroke_) return {};
    const VoxelModel& m = model();
    if (brush.tool == Tool::PickColor || brush.tool == Tool::Move || brush.tool == Tool::SelectRegion || brush.tool == Tool::SelectColor) {
        const auto hit = raycast(m, ray);
        return hit ? Cells{hit->cell} : Cells{};
    }
    if (brush.tool == Tool::SelectArea) return {};
    const auto hit = target(m, ray);
    if (!hit) return {};
    if (brush.tool == Tool::Pen || brush.tool == Tool::Line) return mirror_cells(offset_cells(stamp(), brush_cell(*hit)), m.size(), brush.mirror);
    return {brush_cell(*hit)};
}

// Stage

void Editor::select_node(int node, bool extend) {
    if (!extend) nodes_.clear();
    const auto it = std::find(nodes_.begin(), nodes_.end(), node);
    if (it == nodes_.end()) nodes_.push_back(node);
    else nodes_.erase(it);
    ++revision_;
}
void Editor::set_selected_nodes(std::vector<int> nodes) {
    nodes_ = std::move(nodes);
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

void Editor::add_model(Vec3i size) {
    const auto bounds = selected_bounds();
    const Vec3i at = bounds ? Vec3i{bounds->hi.x + size.x / 2, (bounds->lo.y + bounds->hi.y) / 2, bounds->lo.z + size.z / 2} : Vec3i{0, 0, size.z / 2};
    Added r = add_instance(history_.current(), VoxelModel(size), at);
    apply(std::move(r.doc));
    set_selected_nodes({r.node});
    open_node(r.node);
}

}  // namespace vxl
