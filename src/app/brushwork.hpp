#pragma once

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "core/brush.hpp"
#include "core/edit_ops.hpp"
#include "core/scene.hpp"
#include "core/script.hpp"
#include "core/stamp.hpp"

namespace vxl {

enum class Tool { Pen, Box, Line, Face, Region, Stamp, SelectArea, SelectRegion, SelectColor, Move, PickColor, Object };
constexpr bool is_brush(Tool tool) { return tool <= Tool::Stamp; }
constexpr bool leaves_trail(Tool tool) { return tool == Tool::Pen || tool == Tool::Stamp; }
enum class Action { Attach, Erase, Paint, Script };
enum class Fill { Color, Pattern };
enum class StampKind { Flat, Solid };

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

// How steeply a ray must meet a surface to reach beyond the object on it.
inline constexpr float kGrazing = 0.1f;

int axis_of(Vec3i normal);

struct BrushStroke {
    Tool tool;
    // The object before the stroke. All cells below are its cells, also when it grows.
    ModelPtr base;
    Instance placed;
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
    bool on_sheet = false;
    Box room{};
};

// What a brush does to one object. Cells, normals and rays are those of the object.
class Brushwork {
public:
    // `grows` tells whether the object gets larger where the brush leaves it.
    Brushwork(const BrushSettings& brush, const Instance& placed, const VoxelModel& base, bool grows, int frame) : brush_(brush), placed_(placed), base_(base), grows_(grows), frame_(frame) {}

    // Whether it fills the cell in front of a surface rather than the one behind.
    bool grows_outward() const;
    Vec3i brush_cell(const VoxelHit& hit) const;
    // Where the ray crosses the layer of `through`, inside the model unless that grows.
    Vec3i plane_cell(Vec3i through, Vec3i normal, const Ray& local) const;
    std::array<bool, 3> mirror_axes() const;

    Vec3i stamp_size(Vec3i normal) const;
    Vec3i stamp_corner(Vec3i cell, Vec3i normal, Vec3i size) const;
    Vec3i stamp_anchor(const BrushStroke& s, const Ray& local) const;

    // What the brush leaves at these places, and in the shape between the ends of the stroke.
    std::vector<Print> prints_at(std::span<const Vec3i> places, const BrushStroke& s) const;
    Boxes shape(BrushStroke& s, const Ray& local) const;
    Print inked(Boxes boxes, Vec3i normal) const;
    // The object after the stroke.
    Patch brushed(BrushStroke& s, std::vector<Print> originals) const;
    bool stays_inside(const BrushStroke& s) const;

    // Changes the marked cells, or all of them without marks.
    VoxelModel scripted(const VoxelModel& model, const VoxelModel* marks) const;

private:
    Rotation scene_to_model() const { return placed_.transform.rotation.transposed(); }
    Boxes tip() const;
    Vec3i pattern_size() const;
    Rotation pattern_turn(Vec3i normal) const;
    VoxelModel pattern(const Rotation& turn) const;
    Print stamped(Vec3i anchor, Vec3i normal) const;
    // `seen` and the result are in the axes of the scene.
    VoxelModel script_result(const VoxelModel& seen, const VoxelModel* marks) const;

    const BrushSettings& brush_;
    const Instance& placed_;
    const VoxelModel& base_;
    bool grows_;
    int frame_;
};

}  // namespace vxl
