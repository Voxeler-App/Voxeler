#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "core/edit_ops.hpp"
#include "core/history.hpp"
#include "core/scene.hpp"
#include "render/camera.hpp"

namespace vxl {

enum class Mode { Sculpt, Stage, Render };
enum class Tool { Pen, Box, Line, Face, Region, SelectArea, SelectRegion, SelectColor, Move, PickColor };
enum class Action { Attach, Erase, Paint };
enum class Combine { Replace, Add, Subtract };

struct BrushSettings {
    Tool tool = Tool::Pen;
    Action action = Action::Attach;
    uint8_t color = 1;
    int size = 1;
    bool ball = false;
    int depth = 1;  // layers for the box tool
    std::array<bool, 3> mirror{};
};

struct ScreenArea {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;  // -1..1, y up
};

// Editing state and rules. Knows nothing about windows, panels or the GPU.
class Editor {
public:
    explicit Editor(Document doc);

    const Document& document() const { return draft_ ? *draft_ : history_.current(); }
    // Grows whenever something visible changes.
    int revision() const { return revision_; }
    void load(Document doc);
    void mark_saved() { history_.mark_saved(); }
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

    Mode mode = Mode::Sculpt;
    BrushSettings brush;
    int frame() const { return frame_; }
    void set_frame(int frame);

    // Sculpt
    int active_node() const { return active_node_; }
    void open_node(int node);
    int active_model() const;
    const VoxelModel& model() const;
    void edit_model(VoxelModel model);
    const std::vector<uint8_t>& selection_mask() const { return selection_; }
    bool has_selection() const { return !selection_.empty(); }
    Cells selected_cells() const;
    void select(std::span<const Vec3i> cells, Combine combine);
    void select_all();
    void clear_selection();
    void select_area(const CameraFrame& view, const ScreenArea& area, Combine combine);
    void nudge(Vec3i delta);
    void delete_selected();
    void recolor_selected();
    void copy();
    void cut();
    void paste();
    bool can_paste() const { return clipboard_.has_value(); }
    void turn_model(const Rotation& turn);

    void begin_stroke(const Ray& ray);
    void continue_stroke(const Ray& ray);
    void end_stroke();
    void cancel_stroke();
    bool stroking() const { return stroke_.has_value(); }
    // Cells the brush would affect here, for the cursor.
    Cells hover_cells(const Ray& ray) const;

    // Stage
    const std::vector<int>& selected_nodes() const { return nodes_; }
    void select_node(int node, bool extend);
    void set_selected_nodes(std::vector<int> nodes);
    std::vector<int> highlighted_leaves() const;
    std::optional<WorldBounds> selected_bounds() const;
    void move_nodes(Vec3i delta);
    void draft_move_nodes(Vec3i delta);
    void turn_nodes(const Rotation& turn);
    void duplicate_nodes(bool linked);
    void delete_nodes();
    void group_selected();
    void ungroup_selected();
    void add_model(Vec3i size);

private:
    struct Stroke {
        VoxelModel base;
        Vec3i start;
        Vec3i normal;
        Cells cells;
        Vec3i moved{};
    };
    struct Floating {
        ModelPtr result;
        VoxelModel background;
        Patch patch;
    };

    std::optional<VoxelHit> target(const VoxelModel& model, const Ray& ray) const;
    std::vector<uint8_t> floating_mask(Vec3i delta) const;
    Vec3i brush_cell(const VoxelHit& hit) const;
    Vec3i plane_cell(const Stroke& s, const Ray& ray) const;
    Cells stamp() const;
    Cells shape_cells(const Stroke& s, const Ray& ray) const;
    VoxelModel brushed(const VoxelModel& model, std::span<const Vec3i> cells) const;
    void refresh_after_change();
    void float_selection();

    History history_;
    std::optional<Document> draft_;
    int revision_ = 0;
    int frame_ = 0;
    int active_node_ = -1;
    std::vector<uint8_t> selection_;
    Vec3i selection_size_{};
    std::optional<Patch> clipboard_;
    std::optional<Stroke> stroke_;
    std::optional<Floating> floating_;
    std::vector<int> nodes_;
};

}  // namespace vxl
