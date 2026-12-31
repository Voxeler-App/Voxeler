#pragma once

#include <array>
#include <optional>

#include "format/voxel_model.hpp"

namespace vxl {

// Voxels, and where they start in the cells of a model.
struct Patch {
    Vec3i origin;
    VoxelModel voxels;
};

// A layer of cells across one axis of the scene.
struct WorkPlane {
    int axis = 2;
    int at = 0;
    friend bool operator==(const WorkPlane&, const WorkPlane&) = default;
};

std::optional<Box> content_bounds(const VoxelModel& model);
// Turns about the center.
VoxelModel transformed(const VoxelModel& model, const Rotation& rotation);
Rotation quarter_turn(int axis);
Rotation reflection(int axis);
// Turns up (+z) toward a face normal.
Rotation turn_from_up(Vec3i normal);
// Lays a drawing on a face so it reads upright from outside: x to the right, y up, z out of the face.
Rotation turn_onto_face(Vec3i normal);
VoxelModel shifted_wrapping(const VoxelModel& model, Vec3i delta);
VoxelModel resized(const VoxelModel& model, Vec3i size, Vec3i content_offset);
// Only the voxels in the box, in the same space.
VoxelModel cropped(const VoxelModel& model, const Box& kept);
// Grown so that these cells fit as well, as far as a model can.
Patch with_room(Patch patch, const Box& cells);
VoxelModel fitted(const VoxelModel& model);
VoxelModel hollowed(const VoxelModel& model);
// Fills what cannot be reached from outside, in the most frequent color.
VoxelModel filled(const VoxelModel& model);
// Nearest voxel, any size.
VoxelModel scaled(const VoxelModel& model, Vec3i size);
// Copies side by side along each axis.
VoxelModel repeated(const VoxelModel& model, Vec3i counts);
// Gives every color another one. Empty space stays empty.
VoxelModel remapped(const VoxelModel& model, const std::array<uint8_t, 256>& map);
VoxelModel recolored(const VoxelModel& model, uint8_t from, uint8_t to);

// Marks are a model of the same size, with 1 where a cell is meant.
// Writes `change(color)` into `onto` for every marked voxel of the model. All three have the same size.
template <typename F>
VoxelModel with_marked(VoxelModel onto, const VoxelModel& model, const VoxelModel& marks, const F& change) {
    if (marks.size() != model.size() || onto.size() != model.size()) throw InvalidArgument("the marks do not fit the object");
    for (const PlacedBlock& m : blocks_of(marks)) {
        const Block* from = model.block(m.at);
        if (!from) continue;
        // Kept apart, since `onto` may share the block.
        const Block colors = *from;
        Block& to = onto.edit_block(m.at);
        for (size_t i = 0; i < colors.size(); ++i)
            if ((*m.cells)[i] && colors[i]) to[i] = change(colors[i]);
        onto.drop_if_empty(m.at);
    }
    return onto;
}
std::optional<Patch> lifted(const VoxelModel& model, const VoxelModel& marks);
VoxelModel without_marked(const VoxelModel& model, const VoxelModel& marks);
VoxelModel painted(const VoxelModel& model, const VoxelModel& marks, uint8_t color);
VoxelModel pasted(const VoxelModel& model, const Patch& patch);
// Where the patch would land.
VoxelModel marks_under(const Patch& patch, Vec3i model_size);

}  // namespace vxl
