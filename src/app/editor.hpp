#pragma once

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/brush.hpp"
#include "core/edit_ops.hpp"
#include "core/history.hpp"
#include "core/scene.hpp"
#include "core/script.hpp"
#include "core/stamp.hpp"
#include "render/camera.hpp"

namespace vxl {

enum class Mode { Sculpt, Render };
enum class Tool { Pen, Box, Line, Face, Region, Stamp, SelectArea, SelectRegion, SelectColor, Move, PickColor, Object };
constexpr bool is_brush(Tool tool) { return tool <= Tool::Stamp; }
enum class Action { Attach, Erase, Paint, Script };
enum class Fill { Color, Pattern };
enum class StampKind { Flat, Solid };
enum class Combine { Replace, Add, Subtract };

struct BrushSettings {
    Tool tool = Tool::Pen;
    Action action = Action::Attach;
    uint8_t color = 1;
    int size = 1;
    bool ball = false;
    int depth = 1;  // layers for the box tool
    std::array<bool, 3> mirror{};
    Fill fill = Fill::Color;
    StampKind stamp_kind = StampKind::Flat;  // for the stamp tool and pattern fill
    FlatStamp flat = starter_stamp();
    ModelPtr pattern;
    bool turn_stamp = true;  // stand the pattern on the face it is placed on
    std::shared_ptr<const Script> script;
    std::vector<float> script_values;
};

struct ScreenArea {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;  // -1..1, y up
};

// Editing state and rules. Knows nothing about windows, panels or the GPU.
// Rays, cells and directions passed in or out are in the scene, unless a VoxelModel or its cells are involved.
class Editor {
public:
    explicit Editor(Document doc);

    const Document& document() const { return draft_ ? *draft_ : history_.current(); }
    // Without the live edit.
    const Document& committed() const { return history_.current(); }
    // Grows whenever something visible changes.
    int revision() const { return revision_; }
    void load(Document doc);
    void mark_saved() { history_.mark_saved(); }
    void mark_unsaved() { history_.mark_unsaved(); }
    bool modified() const { return history_.modified(); }
    bool can_undo() const { return history_.can_undo(); }
    bool can_redo() const { return history_.can_redo(); }
    void undo();
    void redo();

    // Live edits, for drags and sliders. One undo step on commit.
    void set_draft(Document doc);
    void commit_draft();
    void cancel_draft();
    void apply(Document doc);
    // While a stroke or another live edit is under way.
    bool editing() const { return stroke_ || draft_; }

    Mode mode = Mode::Sculpt;
    BrushSettings brush;
    // What a brush can build on where there are no voxels: the walls of the edited object, and the ground of the scene.
    bool walls = true, ground = true;
    // Takes the place of both while it is on. It is met from either side, and a voxel in front of it comes first.
    std::optional<WorkPlane> plane;
    void place_plane(int axis);  // through the middle of the object
    // Everything in the object on that side of the layer. The layer itself stays.
    void clear_above_plane();
    void clear_below_plane();
    int frame() const { return frame_; }
    void set_frame(int frame);

    // The object being edited, and every other visible one. Alone, the others are left out.
    const std::optional<Instance>& active() const { return active_; }
    const std::vector<Instance>& others() const { return others_; }
    int active_node() const { return active_ ? active_->node : -1; }
    void set_active(int node);
    bool alone() const { return alone_; }
    void set_alone(bool alone);

    // Sculpt
    int active_model() const { return active_ ? active_->model : 0; }
    const VoxelModel& model() const;
    void edit_model(VoxelModel model);
    // Marks on the selected cells. Null when nothing is selected.
    const ModelPtr& selection() const { return selection_; }
    bool has_selection() const { return selection_ != nullptr; }
    int selected_count() const;
    // Around the selected voxels, in the scene.
    std::optional<Box> selection_box() const;
    void select(const VoxelModel& marks, Combine combine);
    void select_all();
    void clear_selection();
    // The other voxels of the object.
    void invert_selection();
    void select_area(const CameraFrame& view, const ScreenArea& area, Combine combine);
    void nudge(Vec3i delta);
    void delete_selected();
    void recolor_selected();
    void copy();
    void cut();
    void paste();
    bool can_paste() const { return clipboard_.has_value(); }
    // The size and directions as seen in the scene. The voxels stay where they are.
    Vec3i size() const;
    void resize(Vec3i size);
    void stretch(Vec3i size);
    void repeat(Vec3i counts);
    void fit();
    // These change the selection when there is one, and the voxels of the object otherwise.
    void dilate(int reach);
    void erode(int reach);
    void feather(int reach);
    // From the selection, or the whole model when nothing is selected.
    void take_pattern();
    void run_script_on_model();
    // One result per frame, as voxel keys starting at frame 0.
    void run_script_on_frames(int frames);

    void begin_stroke(const Ray& ray);
    void continue_stroke(const Ray& ray);
    // Everywhere the pointer went since the last time.
    void continue_stroke(std::span<const Ray> path);
    void end_stroke();
    void cancel_stroke();
    bool stroking() const { return stroke_.has_value(); }
    // What a click here would do.
    struct Hover {
        std::optional<int> other;  // an object the brush cannot build on, so the click means that one
        Boxes boxes;               // what the brush covers, once for every mirror image
        Boxes drawing;             // the voxels of a flat stamp, next to the side it lies on
        Vec3i side{};
    };
    Hover hover(const Ray& ray) const;
    std::optional<InstanceHit> pick(const Ray& ray) const;
    std::optional<uint8_t> color_at(const Ray& ray) const;

    // Objects. While there are any, at least one is selected and the edited one is among them.
    const std::vector<int>& selected_nodes() const { return nodes_; }
    void select_node(int node, bool extend);
    void set_selected_nodes(std::vector<int> nodes);
    void select_tagged(const std::string& tag);
    // Those whose voxels all lie in the area. A group counts as one.
    void select_nodes_in(const CameraFrame& view, const ScreenArea& area, Combine combine);
    // Everything else at the top of the scene.
    void invert_selected_nodes();
    void unlink_selected();
    std::vector<int> highlighted_leaves() const;
    std::optional<Box> selected_bounds() const;
    void move_nodes(Vec3i delta);
    void draft_move_nodes(Vec3i delta);
    void turn_nodes(const Rotation& turn);
    void duplicate_nodes(bool linked);
    void delete_nodes();
    void group_selected();
    void ungroup_selected();
    void add_model(Vec3i size);
    void align_selected(int axis, Edge edge);
    void ground_selected();
    void combine_selected(Boolean how);
    // Joins another scene as one group. Replaces a scene without voxels.
    void add_scene(const Document& other, const std::string& name);

private:
    struct Floating {
        ModelPtr result;
        ModelPtr background;
        Patch patch;
        Vec3i low{};  // where the result starts in the background
    };
    // A step that took the selection along, as undo and redo have to.
    struct Move {
        std::weak_ptr<const VoxelModel> from, to;
        ModelPtr selection_from, selection_to;
    };
    struct Stroke {
        Tool tool;
        // The object before the stroke. All cells below are its cells, also when it grows.
        ModelPtr base;
        Instance placed;
        ModelPtr selection;
        Vec3i start;
        Vec3i normal;
        // The last surface pointed at, for shapes that run from corner to corner.
        Vec3i end;
        Vec3i end_normal;
        std::optional<Boxes> surface{};  // for the face and region tools
        Boxes shape{};
        std::vector<Vec3i> trail{};  // where the pen or stamp has been
        std::optional<Patch> result{};
        std::optional<VoxelModel> marks{};  // the cells a script may change
        std::optional<VoxelModel> seen{};   // the base in the axes of the scene, for scripts
        std::optional<Floating> lifted{}, dropped{};  // the voxels being moved, where they were and where they are now
        Vec3i moved{};
        bool on_sheet = false;
        Box room{};
    };

    // What a ray meets first: a place to work in the edited model, or another object.
    struct Aim {
        std::optional<VoxelHit> hit;
        std::optional<int> other;
    };
    Aim aim(const VoxelModel& model, const Ray& ray) const;
    // Before the stroke, if there is one.
    const Instance& placed() const { return stroke_ ? stroke_->placed : *active_; }
    const VoxelModel& base() const { return stroke_ ? *stroke_->base : model(); }
    Ray to_model(const Ray& ray) const { return model_ray(placed(), base().size(), ray); }
    // The work plane, or the ground of the scene.
    std::optional<WorkPlane> sheet() const;
    std::optional<VoxelHit> sheet_under(const Ray& ray) const;
    bool is_on_sheet(const VoxelHit& hit) const;
    void keep_layers(int first, int last);
    Box room_around(const VoxelHit& hit) const;
    // Whether the object gets larger where the brush or the moved voxels leave it.
    bool grows() const { return growable_ && (brush.tool == Tool::Move || (is_brush(brush.tool) && brush.action == Action::Attach)); }
    Rotation scene_to_model() const { return active_->transform.rotation.transposed(); }
    // The cells of the edited model in this part of the scene.
    Box model_box(const Box& scene) const;
    Vec3i low_corner(Vec3i model_size) const;
    void replace_model(VoxelModel model, Vec3i old_cell, Vec3i new_cell);
    void edit_edge(VoxelModel (*of_selection)(const VoxelModel&, const VoxelModel&, int), VoxelModel (*of_object)(const VoxelModel&, int), int reach);
    void edit_as_seen(const std::function<VoxelModel(const VoxelModel&)>& edit);
    ModelPtr model_ptr() const { return document().models[static_cast<size_t>(active_model())]; }
    Vec3i brush_cell(const VoxelHit& hit) const;
    // Where the ray crosses the layer of `through`, inside the model unless that grows.
    Vec3i plane_cell(Vec3i through, Vec3i normal, const Ray& local) const;
    Boxes tip() const;
    bool grows_outward() const;
    std::array<bool, 3> mirror_axes() const;
    Vec3i pattern_size() const;
    Rotation pattern_turn(Vec3i normal) const;
    VoxelModel pattern(const Rotation& turn) const;
    Vec3i stamp_corner(Vec3i cell, Vec3i normal, Vec3i size) const;
    Vec3i stamp_anchor(const Stroke& s, const Ray& local) const;
    ScriptInputs script_inputs(int frame) const;
    // Changes the marked cells, or all of them without marks. `seen` and the result are in the axes of the scene.
    VoxelModel script_result(const VoxelModel& seen, const VoxelModel* marks, int frame) const;
    VoxelModel scripted(const VoxelModel& model, const VoxelModel* marks, int frame) const;
    Boxes shape(Stroke& s, const Ray& ray) const;
    std::vector<Vec3i> follow(Stroke& s, std::span<const Ray> path) const;
    std::vector<Print> prints_at(std::span<const Vec3i> places, const Stroke& s) const;
    Print inked(Boxes boxes, Vec3i normal) const;
    Print stamped(Vec3i anchor, Vec3i normal) const;
    Patch brushed(Stroke& s, std::vector<Print> originals) const;
    bool stays_inside(const Stroke& s) const;
    void drag_selection(const Ray& ray);
    // Shows the voxels where they are now, as a live edit. Returns where the object starts then, in the background.
    Vec3i draft_floating(const Floating& f);
    void refresh_after_change();
    void find_active(int node);
    void follow_selection();
    // The selection lifted off the model, so repeated moves do not eat the voxels they pass over.
    std::optional<Floating> floated_selection() const;
    // Commits the live edit that shows the voxels here.
    void drop(Floating f, ModelPtr selection_before);
    void step(void (History::*to)());

    History history_;
    std::optional<Document> draft_;
    int revision_ = 0;
    int frame_ = 0;
    std::optional<Instance> active_;
    std::vector<Instance> others_;
    bool growable_ = false;
    bool alone_ = false;
    ModelPtr selection_;
    std::optional<Patch> clipboard_;  // as seen in the scene, from the low corner of the object
    std::optional<Stroke> stroke_;
    std::optional<Floating> floating_;
    std::vector<Move> moves_;
    std::vector<int> nodes_;
};

}  // namespace vxl
