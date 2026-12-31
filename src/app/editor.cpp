#include "editor.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include "core/edges.hpp"
#include "core/import.hpp"
#include "core/tags.hpp"

namespace vxl {
namespace {

bool is_inside(const Parents& parents, int node, const std::set<int>& groups) {
    for (auto up = parents.find(node); up != parents.end(); up = parents.find(up->second))
        if (groups.contains(up->second)) return true;
    return false;
}

bool node_exists(const Document& doc, int id) {
    const auto it = doc.nodes.find(id);
    return it != doc.nodes.end() && std::holds_alternative<TransformNode>(it->second);
}

ScreenArea sorted(const ScreenArea& a) { return {std::min(a.x0, a.x1), std::min(a.y0, a.y1), std::max(a.x0, a.x1), std::max(a.y0, a.y1)}; }
bool holds(const ScreenArea& a, const ScreenPoint& p) { return p.in_front && p.x >= a.x0 && p.x <= a.x1 && p.y >= a.y0 && p.y <= a.y1; }

}  // namespace

Editor::Editor(Document doc) : history_(std::move(doc)) { refresh_after_change(); }

void Editor::load(Document doc) {
    history_ = History(std::move(doc));
    draft_.reset();
    stroke_.reset();
    selection_.replace(nullptr);
    nodes_.clear();
    active_.reset();
    alone_ = false;
    plane.reset();
    frame_ = 0;
    refresh_after_change();
}

void Editor::refresh_after_change() {
    ++revision_;
    std::erase_if(nodes_, [&](int id) { return !node_exists(document(), id); });
    find_active(active_node());
    follow_selection();
    if (has_selection() && model().size() != selection()->size()) clear_selection();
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
    growable_ = active_ && can_resize_in_place(document(), active_model());
    if (active_node() != before) clear_selection();
}

void Editor::follow_selection() {
    if (!active_) return;
    if (nodes_.empty()) nodes_ = {active_->node};
    const std::vector<int> leaves = highlighted_leaves();
    if (leaves.empty() || std::find(leaves.begin(), leaves.end(), active_->node) != leaves.end()) return;
    find_active(leaves.back());
}

void Editor::step(void (History::*to)()) {
    cancel_stroke();
    cancel_draft();
    const ModelPtr before = active_ ? model_ptr() : nullptr;
    (history_.*to)();
    refresh_after_change();
    if (!before || !active_) return;
    selection_.follow(before, model_ptr());
}
void Editor::undo() { step(&History::undo); }
void Editor::redo() { step(&History::redo); }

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
    cancel_stroke();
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

RenderSettings Editor::render_settings() const { return render_settings_from(document().render_objects); }
Document Editor::document_with(const RenderSettings& s) const {
    Document doc = document();
    doc.render_objects = with_render_settings(doc.render_objects, s);
    return doc;
}

// Selection

int Editor::selected_count() const {
    int count = 0;
    if (has_selection())
        for_each_voxel(*selection(), [&](Vec3i p, uint8_t) { count += model().at(p) != 0 ? 1 : 0; });
    return count;
}

std::optional<Box> Editor::selection_box() const {
    if (!has_selection()) return std::nullopt;
    const VoxelModel& m = model();
    std::optional<Box> box;
    for_each_voxel(*selection(), [&](Vec3i p, uint8_t) {
        if (m.at(p) != 0) box = joined(box, box_between(p, p));
    });
    return box ? std::optional(world_box(*active_, m.size(), *box)) : std::nullopt;
}

void Editor::select(const VoxelModel& marks, Combine combine) {
    const VoxelModel& m = model();
    if (marks.size() != m.size()) throw InvalidArgument("the marks do not fit the object");
    const uint8_t chosen = combine == Combine::Subtract ? 0 : 1;
    VoxelModel next = with_marked(combine == Combine::Replace || !has_selection() ? VoxelModel(m.size()) : *selection(), m, marks, [&](uint8_t) { return chosen; });
    selection_.replace(content_bounds(next) ? std::make_shared<VoxelModel>(std::move(next)) : nullptr);
    ++revision_;
}

void Editor::select_all() { select(model(), Combine::Replace); }

void Editor::clear_selection() {
    selection_.land();
    if (!has_selection()) return;
    selection_.replace(nullptr);
    ++revision_;
}

void Editor::invert_selection() {
    if (!active_) return;
    select(has_selection() ? without_marked(model(), *selection()) : model(), Combine::Replace);
}

void Editor::select_area(const CameraFrame& view, const ScreenArea& corners, Combine combine) {
    const ScreenArea area = sorted(corners);
    if (!active_) return;
    const Vec3i size = model().size();
    VoxelModel marks(size);
    for_each_voxel(model(), [&](Vec3i p, uint8_t) {
        const ScreenPoint s = project(view, to_float(world_cell(*active_, size, p)) + Vec3f{0.5f, 0.5f, 0.5f});
        if (holds(area, s)) marks.set(p, 1);
    });
    select(marks, combine);
}

void Editor::drop(Floating f, ModelPtr selection_before) {
    const ModelPtr from = history_.current().models[static_cast<size_t>(active_model())];
    commit_draft();
    f.result = model_ptr();
    selection_.keep(std::move(f), from, std::move(selection_before));
}

void Editor::nudge(Vec3i scene_delta) {
    const Vec3i delta = scene_to_model() * scene_delta;
    if (!has_selection()) {
        edit_model(shifted_wrapping(model(), delta));
        return;
    }
    auto next = selection_.lifted_from(model_ptr());
    if (!next) return;
    next->patch.origin = next->patch.origin + delta;
    const ModelPtr before = selection();
    next->low = draft_floating(*next);
    drop(std::move(*next), before);
}

void Editor::delete_selected() {
    if (!has_selection()) return;
    edit_model(without_marked(model(), *selection()));
    clear_selection();
}

void Editor::recolor_selected() {
    if (has_selection()) edit_model(painted(model(), *selection(), brush.color));
}

Box Editor::model_box(const Box& scene) const {
    const Vec3i size = model().size();
    return box_between(model_cell(*active_, size, scene.lo), model_cell(*active_, size, scene.hi - Vec3i{1, 1, 1}));
}

void Editor::copy() {
    if (!has_selection()) return;
    const auto patch = lifted(model(), *selection());
    if (!patch) return;
    const Box shown = world_box(*active_, model().size(), moved(patch->voxels.box(), patch->origin));
    clipboard_ = Patch{shown.lo - instance_bounds(document(), *active_).lo, transformed(patch->voxels, active_->transform.rotation)};
}
void Editor::cut() {
    copy();
    delete_selected();
}

void Editor::paste() {
    if (!clipboard_ || !active_) return;
    const Box shown = moved(clipboard_->voxels.box(), clipboard_->origin + instance_bounds(document(), *active_).lo);
    Floating next{nullptr, model_ptr(), {model_box(shown).lo, transformed(clipboard_->voxels, scene_to_model())}};
    const ModelPtr before = selection();
    next.low = draft_floating(next);
    drop(std::move(next), before);
}

Vec3i Editor::draft_floating(const Floating& f) {
    Patch room{{}, *f.background};
    if (growable_) room = with_room(std::move(room), moved(f.patch.voxels.box(), f.patch.origin));
    const Patch patch{f.patch.origin - room.origin, f.patch.voxels};
    Document next = with_resized_model(history_.current(), active_model(), pasted(room.voxels, patch), -f.low, -room.origin);
    selection_.show(std::make_shared<VoxelModel>(marks_under(patch, room.voxels.size())));
    set_draft(std::move(next));
    return room.origin;
}

// Sizes

Vec3i Editor::size() const { return turned_size(model().size(), active_->transform.rotation); }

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
    VoxelModel next = transformed(edit(transformed(model(), active_->transform.rotation)), scene_to_model());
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
void Editor::fit() {
    if (const auto content = content_bounds(model())) replace_model(fitted(model()), content->lo, {});
}

void Editor::dilate(int reach) {
    if (has_selection()) return select(dilated_marks(model(), *selection(), reach), Combine::Replace);
    Patch grown = dilated(model(), reach);
    replace_model(std::move(grown.voxels), {}, -grown.origin);
}
void Editor::edit_edge(VoxelModel (*of_selection)(const VoxelModel&, const VoxelModel&, int), VoxelModel (*of_object)(const VoxelModel&, int), int reach) {
    VoxelModel next = has_selection() ? of_selection(model(), *selection(), reach) : of_object(model(), reach);
    if (!content_bounds(next)) throw InvalidArgument("nothing would be left at this distance");
    if (has_selection()) select(next, Combine::Replace);
    else edit_model(std::move(next));
}
void Editor::erode(int reach) { edit_edge(eroded_marks, eroded, reach); }
void Editor::feather(int reach) { edit_edge(feathered_marks, feathered, reach); }

void Editor::take_stamp() {
    if (!content_bounds(model())) throw InvalidArgument("the object is empty");
    const auto patch = has_selection() ? lifted(model(), *selection()) : std::nullopt;
    brush.solid = std::make_shared<VoxelModel>(transformed(patch ? patch->voxels : fitted(model()), active_->transform.rotation));
}

void Editor::run_script_on_model() { edit_model(work().scripted(model(), selection().get(), 1)); }

void Editor::run_script_on_frames(int frames) {
    if (frames < 1 || frames > 240) throw InvalidArgument("frames must be 1 to 240");
    if (!active_) throw InvalidArgument("there is no object to animate");
    const int node = active_->node;
    const ModelPtr base = model_ptr(), marks = selection();
    Document doc = history_.current();
    for (int f = 0; f < frames; ++f) {
        doc = with_model_key(doc, node, f);
        const std::vector<Instance> instances = flatten(doc, f);
        const auto it = std::find_if(instances.begin(), instances.end(), [&](const Instance& i) { return i.node == node; });
        if (it == instances.end()) throw SceneError("the object is gone");
        doc = with_model(doc, it->model, Brushwork(brush, *active_, *base, grows(), f).scripted(*base, marks.get(), frames));
    }
    apply(std::move(doc));
}

// The work plane

void Editor::place_plane(int axis) {
    const Box around = active_ ? instance_bounds(document(), *active_) : Box{};
    plane = WorkPlane{axis, around.lo[axis] + (around.hi[axis] - around.lo[axis]) / 2};
}

void Editor::keep_layers(int first, int last) {
    if (!plane || !active_) return;
    Box kept = instance_bounds(document(), *active_);
    kept.lo[plane->axis] = std::max(kept.lo[plane->axis], first);
    kept.hi[plane->axis] = std::min(kept.hi[plane->axis], last + 1);
    edit_model(kept.lo[plane->axis] < kept.hi[plane->axis] ? cropped(model(), model_box(kept)) : VoxelModel(model().size()));
}
void Editor::clear_above_plane() {
    if (plane) keep_layers(std::numeric_limits<int>::min(), plane->at);
}
void Editor::clear_below_plane() {
    if (plane) keep_layers(plane->at, std::numeric_limits<int>::max() - 1);
}

// Strokes

Editor::Aim Editor::aim(const VoxelModel& m, const Ray& ray) const {
    const bool editable = active_ && active_->visible, builds = editable && is_brush(brush.tool) && work().grows_outward();
    Aim best;
    if (editable) {
        const Ray local = to_model(ray);
        best.hit = raycast(m, local);
        const bool lands = builds && (!stroke_ || stroke_->on_sheet);
        if (!best.hit && builds && walls && !plane) {
            best.hit = raycast_far_wall(m.size(), local);
            // A wall hit is already the cell to fill. Step back so it reads like a hit on a voxel behind it.
            if (best.hit) best.hit->cell = best.hit->cell - best.hit->normal;
        }
        if (lands && (plane || (!best.hit && grows())))
            if (const auto met = sheet_under(ray); met && (!best.hit || met->distance <= best.hit->distance + 1e-3f)) best.hit = met;
    }
    const auto near = pick_instance(document(), others_, ray);
    // The margin lets a floor win over a surface it rests on.
    if (!near || (best.hit && best.hit->distance <= near->voxel.distance + 1e-3f)) return best;
    if (builds) {
        const Instance& i = near->instance;
        const Vec3i cell = world_cell(i, document().models[static_cast<size_t>(i.model)]->size(), near->voxel.cell);
        const VoxelHit surface{model_cell(placed(), m.size(), cell), scene_to_model() * (i.transform.rotation * near->voxel.normal), near->voxel.distance};
        if (m.contains(surface.cell + surface.normal)) return {surface, std::nullopt};
    }
    return {std::nullopt, near->instance.node};
}

std::optional<WorkPlane> Editor::sheet() const { return plane || !ground ? plane : WorkPlane{}; }

// Toward the horizon a pixel covers too much of it to aim. The ground is only met from above.
std::optional<VoxelHit> Editor::sheet_under(const Ray& ray) const {
    const auto s = sheet();
    if (!s) return std::nullopt;
    const float toward = ray.direction[s->axis], t = (static_cast<float>(s->at) - ray.origin[s->axis]) / toward;
    if (std::abs(toward) < kGrazing || t <= 0.0f || (!plane && toward > 0.0f)) return std::nullopt;
    Vec3i cell = floor_to_int(ray.origin + ray.direction * t);
    cell[s->axis] = s->at - 1;
    const VoxelHit hit{model_cell(placed(), base().size(), cell), scene_to_model() * unit_axis(s->axis), t};
    return grows() || base().contains(hit.cell + hit.normal) ? std::optional(hit) : std::nullopt;
}

bool Editor::is_on_sheet(const VoxelHit& hit) const {
    const auto s = sheet();
    return s && active_->transform.rotation * hit.normal == unit_axis(s->axis) && world_cell(*active_, model().size(), hit.cell)[s->axis] == s->at - 1;
}

// As far as the object may grow in a stroke that starts here: not through the wall or ground it starts on, nor into the ground from above.
Box Editor::room_around(const VoxelHit& hit) const {
    const Vec3i size = model().size(), far = Vec3i{1, 1, 1} * (2 * kMaxModelSize);
    Box room{-far, far};
    const auto stop_at = [&](Vec3i cell, Vec3i away) {
        const int axis = axis_of(away);
        if (away[axis] > 0) room.lo[axis] = std::max(room.lo[axis], cell[axis] + 1);
        else room.hi[axis] = std::min(room.hi[axis], cell[axis]);
    };
    if (!model().contains(hit.cell) && !(plane && is_on_sheet(hit))) stop_at(hit.cell, hit.normal);
    const bool above = instance_bounds(document(), *active_).lo.z >= 0 && world_cell(*active_, size, work().brush_cell(hit)).z >= 0;
    if (ground && above) stop_at(model_cell(*active_, size, {0, 0, -1}), scene_to_model() * Vec3i{0, 0, 1});
    const std::array<bool, 3> mirrored = work().mirror_axes();
    const Box image{size - room.hi, size - room.lo};
    for (int a = 0; a < 3; ++a)
        if (mirrored[static_cast<size_t>(a)]) room.lo[a] = std::max(room.lo[a], image.lo[a]), room.hi[a] = std::min(room.hi[a], image.hi[a]);
    return room;
}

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

// Adds where the rays lead to the trail. Returns only the new places.
std::vector<Vec3i> Editor::follow(Stroke& s, std::span<const Ray> path) const {
    std::vector<Vec3i> added;
    for (const Ray& ray : path) {
        Vec3i place = s.start;
        if (s.tool == Tool::Stamp) {
            place = work().stamp_anchor(s, to_model(ray));
        } else {
            const auto hit = aim(*s.base, ray).hit;
            if (!hit) continue;
            place = work().brush_cell(*hit);
        }
        if (std::find(s.trail.begin(), s.trail.end(), place) != s.trail.end()) continue;
        s.trail.push_back(place);
        added.push_back(place);
    }
    return added;
}

void Editor::begin_stroke(const Ray& ray) {
    cancel_stroke();
    if (!active_ || !active_->visible) return;
    const VoxelModel& m = model();
    if (brush.tool == Tool::Move) {
        const auto hit = raycast(m, to_model(ray));
        if (!hit) return;
        if (!has_selection()) select_all();
        auto floated = selection_.lifted_from(model_ptr());
        if (!floated) return;
        stroke_ = Stroke{{brush.tool, model_ptr(), *active_, hit->cell, hit->normal, hit->cell, hit->normal}, selection()};
        stroke_->lifted = std::move(floated);
        return;
    }
    const auto hit = aim(m, ray).hit;
    if (!hit) return;
    selection_.land();
    const Vec3i start = work().brush_cell(*hit);
    stroke_ = Stroke{{brush.tool, model_ptr(), *active_, start, hit->normal, start, hit->normal}, selection()};
    stroke_->room = room_around(*hit);
    if (work().stays_inside(*stroke_)) stroke_->room = overlap(stroke_->room, model().box());
    stroke_->on_sheet = is_on_sheet(*hit);
    try {
        continue_stroke(ray);
    } catch (const std::exception&) {
        cancel_stroke();
        throw;
    }
}

void Editor::drag_selection(const Ray& ray) {
    const Vec3i delta = work().plane_cell(stroke_->start + stroke_->moved, stroke_->normal, to_model(ray)) - stroke_->start;
    if (delta == stroke_->moved) return;
    stroke_->moved = delta;
    Floating next = *stroke_->lifted;
    next.patch.origin = next.patch.origin + delta;
    next.low = draft_floating(next);
    stroke_->dropped = std::move(next);
}

void Editor::continue_stroke(const Ray& ray) { continue_stroke(std::span(&ray, 1)); }

void Editor::continue_stroke(std::span<const Ray> path) {
    if (!stroke_ || path.empty()) return;
    Stroke& s = *stroke_;
    const Ray& ray = path.back();
    if (s.tool == Tool::Move) return drag_selection(ray);
    const Brushwork brushing = work();
    if (leaves_trail(s.tool)) {
        const std::vector<Vec3i> places = follow(s, path);
        if (places.empty()) return;
        s.result = brushing.brushed(s, brushing.prints_at(places, s));
    } else {
        if (s.tool == Tool::Box || s.tool == Tool::Line) {
            const bool stays = brushing.stays_inside(s);
            const auto hit = aim(*s.base, ray).hit;
            if (hit && (!stays || s.base->contains(hit->cell) || s.base->contains(brushing.brush_cell(*hit)))) s.end = brushing.brush_cell(*hit), s.end_normal = hit->normal;
            else if (stays && walls && !plane && brushing.grows_outward()) s.end = nearest_on_far_wall(s.base->size(), to_model(ray));
            // Off the object, the end slides on along the surface it was on.
            else s.end = brushing.plane_cell(s.end, s.end_normal, to_model(ray));
            if (stays) s.end = clamp(s.end, Vec3i{}, s.base->size() - Vec3i{1, 1, 1});
        }
        Boxes next = brushing.shape(s, to_model(ray));
        if (s.result && next == s.shape) return;
        s.shape = std::move(next);
        s.result = brushing.brushed(s, {brushing.inked(s.shape, s.normal)});
    }
    const auto& [origin, voxels] = *s.result;
    Document next = with_resized_model(history_.current(), active_model(), voxels, {}, -origin);
    if (s.selection) selection_.show(voxels.size() == s.base->size() ? s.selection : std::make_shared<VoxelModel>(resized(*s.selection, voxels.size(), -origin)));
    set_draft(std::move(next));
}

void Editor::end_stroke() {
    if (!stroke_) return;
    Stroke done = std::move(*stroke_);
    stroke_.reset();
    if (!draft_ || model() == *done.base) cancel_draft();
    else if (done.dropped) drop(std::move(*done.dropped), done.selection);
    else commit_draft();
}

void Editor::cancel_stroke() {
    if (!stroke_) return;
    selection_.show(stroke_->selection);
    stroke_.reset();
    cancel_draft();
}

Editor::Hover Editor::hover(const Ray& ray) const {
    if (stroke_ || brush.tool == Tool::SelectArea || brush.tool == Tool::Object) return {};
    Hover out;
    if (brush.tool == Tool::PickColor) {
        if (const auto hit = pick(ray)) out.boxes = {world_box(hit->instance, document().models[static_cast<size_t>(hit->instance.model)]->size(), box_between(hit->voxel.cell, hit->voxel.cell))};
        return out;
    }
    const VoxelModel& m = model();
    const Aim aimed = aim(m, ray);
    out.other = aimed.other;
    if (!aimed.hit) return out;
    const Vec3i cell = is_brush(brush.tool) ? work().brush_cell(*aimed.hit) : aimed.hit->cell, normal = aimed.hit->normal;
    const auto show = [&](const Box& box) { out.boxes.push_back(world_box(*active_, m.size(), box)); };
    if (brush.tool == Tool::Stamp) {
        if (brush.stamp_kind == StampKind::Solid && !brush.solid) return out;
        const Vec3i size = work().stamp_size(normal);
        show(moved({{}, size}, work().stamp_corner(cell, normal, size)));
        if (brush.stamp_kind == StampKind::Solid) return out;
        out.side = active_->transform.rotation * normal;
        const int axis = axis_of(out.side);
        const VoxelModel drawing = transformed(stamp_model(brush.flat, brush.color), turn_onto_face(out.side));
        for (const Box& run : runs_of(drawing))
            if (out.side[axis] > 0 ? run.hi[axis] == drawing.size()[axis] : run.lo[axis] == 0) out.drawing.push_back(moved(run, out.boxes.front().lo));
    } else if (brush.tool == Tool::Voxel || brush.tool == Tool::Line) {
        const Box around = moved(turned(cube_boxes(brush.size).front(), scene_to_model()), cell);
        for (const Print& print : with_mirrors(colored({around}, brush.color), m.size(), work().mirror_axes())) show(print.boxes.front());
    } else {
        show(box_between(cell, cell));
    }
    return out;
}

// Objects

void Editor::select_node(int node, bool extend) {
    if (!extend) nodes_.clear();
    const auto it = std::find(nodes_.begin(), nodes_.end(), node);
    if (it != nodes_.end()) {
        nodes_.erase(it);
    } else {
        // A group already stands for everything in it.
        const Parents parents = parents_of(document());
        std::erase_if(nodes_, [&](int other) { return is_inside(parents, node, {other}) || is_inside(parents, other, {node}); });
        nodes_.push_back(node);
    }
    follow_selection();
    ++revision_;
}
void Editor::set_selected_nodes(std::vector<int> nodes) {
    nodes_ = std::move(nodes);
    follow_selection();
    ++revision_;
}

void Editor::select_tagged(const std::string& tag) {
    std::vector<int> top = tagged_nodes(document(), tag);
    const std::set<int> tagged(top.begin(), top.end());
    std::erase_if(top, [&, parents = parents_of(document())](int n) { return is_inside(parents, n, tagged); });
    set_selected_nodes(std::move(top));
}

void Editor::select_nodes_in(const CameraFrame& view, const ScreenArea& corners, Combine combine) {
    const ScreenArea area = sorted(corners);
    const Parents parents = parents_of(document());
    std::map<int, bool> inside;
    for (const Instance& i : flatten(document(), frame_)) {
        if (!i.visible) continue;
        const VoxelModel& m = *document().models[static_cast<size_t>(i.model)];
        const Box b = world_box(i, m.size(), content_bounds(m).value_or(m.box()));
        bool whole = true;
        for (const int x : {b.lo.x, b.hi.x})
            for (const int y : {b.lo.y, b.hi.y})
                for (const int z : {b.lo.z, b.hi.z}) {
                    whole = whole && holds(area, project(view, to_float({x, y, z})));
                }
        bool& all = inside.try_emplace(top_level_node(parents, i.node), true).first->second;
        all = all && whole;
    }
    std::set<int> found;
    for (const auto& [node, in] : inside)
        if (in) found.insert(node);
    std::vector<int> next = combine == Combine::Replace ? std::vector<int>{} : nodes_;
    // A group stands for everything in it.
    std::erase_if(next, [&](int other) { return found.contains(other) || is_inside(parents, other, found); });
    if (combine != Combine::Subtract) next.insert(next.end(), found.begin(), found.end());
    if (!next.empty()) set_selected_nodes(std::move(next));
}

void Editor::invert_selected_nodes() {
    const Parents parents = parents_of(document());
    std::set<int> taken;
    for (const int n : nodes_) taken.insert(top_level_node(parents, n));
    std::vector<int> others = root_group(document()).children;
    std::erase_if(others, [&](int n) { return taken.contains(n); });
    if (!others.empty()) set_selected_nodes(std::move(others));
}

bool Editor::any_shown(std::span<const int> nodes) const {
    return std::any_of(nodes.begin(), nodes.end(), [&](int n) { return !is_hidden(transform_node(document(), n).attributes); });
}

void Editor::toggle_shown(std::span<const int> nodes) {
    const bool shown = any_shown(nodes);
    Document next = document();
    for (const int n : nodes) next = with_visibility(std::move(next), n, !shown);
    apply(std::move(next));
}

void Editor::unlink_selected() { apply(with_own_voxels(history_.current(), nodes_)); }

std::vector<int> Editor::highlighted_leaves() const {
    std::vector<int> out;
    for (const int n : nodes_) {
        const std::vector<int> leaves = leaf_nodes(document(), n);
        out.insert(out.end(), leaves.begin(), leaves.end());
    }
    return out;
}

std::optional<Box> Editor::selected_bounds() const { return node_bounds(document(), nodes_, frame_); }

void Editor::draft_move_nodes(Vec3i delta) { set_draft(moved_nodes(history_.current(), nodes_, frame_, delta)); }
void Editor::move_nodes(Vec3i delta) {
    if (nodes_.empty()) return;
    draft_move_nodes(delta);
    commit_draft();
}

void Editor::turn_nodes(const Rotation& turn) {
    if (nodes_.empty()) return;
    const Transform first = compose(parent_transform(document(), nodes_.front(), frame_), key_at(transform_node(document(), nodes_.front()), frame_).transform);
    apply(turned_nodes(history_.current(), nodes_, frame_, turn, first.translation));
}

void Editor::duplicate_nodes(bool linked) {
    const auto bounds = selected_bounds();
    if (!bounds) return;
    const Vec3i offset{bounds->size().x, 0, 0};
    Document doc = history_.current();
    std::vector<int> copies;
    for (const int n : nodes_) {
        Added r = linked ? duplicate_linked(doc, n, frame_, offset) : duplicate_unique(doc, n, frame_, offset);
        doc = std::move(r.doc);
        copies.push_back(r.node);
    }
    apply(std::move(doc));
    set_selected_nodes(std::move(copies));
}

void Editor::delete_nodes() {
    if (nodes_.empty()) return;
    apply(remove_nodes(history_.current(), nodes_));
}

void Editor::add(Added r) {
    apply(std::move(r.doc));
    set_selected_nodes({r.node});
}

void Editor::group_selected() {
    if (nodes_.empty()) return;
    add(group_nodes(history_.current(), nodes_));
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
    std::vector<Box> taken;
    for (const Instance& i : flatten(doc, frame_)) taken.push_back(instance_bounds(doc, i));
    std::sort(taken.begin(), taken.end(), [](const Box& a, const Box& b) { return a.lo.x < b.lo.x; });
    for (const Box& b : taken) {
        if (touches({low, low + size}, b)) low.x = b.hi.x;
    }
    add(add_instance(doc, VoxelModel(size), low + size / 2, frame_));
}

void Editor::align_selected(int axis, Edge edge) {
    if (!nodes_.empty()) apply(aligned_nodes(history_.current(), nodes_, frame_, axis, edge));
}
void Editor::ground_selected() {
    if (!nodes_.empty()) apply(grounded_nodes(history_.current(), nodes_, frame_));
}
void Editor::combine_selected(Boolean how) {
    if (nodes_.empty()) return;
    add(combined_nodes(history_.current(), nodes_, frame_, how));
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
    set_selected_nodes({root_group(document()).children.back()});
}

}  // namespace vxl
