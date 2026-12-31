#pragma once

#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "format/document.hpp"
#include "format/limits.hpp"
#include "raycast.hpp"

namespace vxl {

struct Instance {
    int node = 0;  // transform node placing the shape
    int model = 0;
    Transform transform;
    bool visible = true;
    friend bool operator==(const Instance&, const Instance&) = default;
};
struct InstanceHit {
    Instance instance;
    VoxelHit voxel;  // in the model's own cells
};

// Throws when it is beyond the limits.
Document within_limits(Document doc);

std::vector<Instance> flatten(const Document& doc, int frame);
int last_frame(const Document& doc);
// Those at which something may change, and 0.
std::set<int> key_frames(const Document& doc);
// How many frames of the animation pass in a second.
inline constexpr int kUsualRate = 8, kHighestRate = 60;
int frame_rate(const Document& doc);
// In a video that plays the animation over and over: which frame a picture shows, and how many pictures end where the first one began. That
// is the number next to the one given.
int frame_at(const Document& doc, int picture, int pictures_per_second);
int in_whole_loops(const Document& doc, int pictures, int pictures_per_second);
Document with_frame_rate(Document doc, int rate);
const TransformKey& key_at(const TransformNode& node, int frame);
// Holds every top level node.
const GroupNode& root_group(const Document& doc);
int next_node_id(const Document& doc);
std::optional<int> parent_group(const Document& doc, int transform_node);
// The transform node that places this one's group. Nothing is above the root.
std::optional<int> parent_node(const Document& doc, int transform_node);
bool is_hidden(const Dict& attributes);
inline const VoxelModel& model_at(const Document& doc, int model) { return *doc.models[static_cast<size_t>(model)]; }
Vec3i world_cell(const Instance& instance, Vec3i model_size, Vec3i cell);
Vec3i model_cell(const Instance& instance, Vec3i model_size, Vec3i world);
Ray model_ray(const Instance& instance, Vec3i model_size, const Ray& world);
// Cells of the model, in the scene.
Box world_box(const Instance& instance, Vec3i model_size, const Box& cells);
Box instance_bounds(const Document& doc, const Instance& instance);
// Nearest voxel of the visible ones among these.
std::optional<InstanceHit> pick_instance(const Document& doc, std::span<const Instance> instances, const Ray& ray);

Transform parent_transform(const Document& doc, int transform_node, int frame);
// The ancestor directly under the root group, or the node itself.
// The transform node above each one.
using Parents = std::map<int, int>;
Parents parents_of(const Document& doc);
int top_level_node(const Parents& parents, int transform_node);
// Leaf instances below a node, itself included.
std::vector<int> leaf_nodes(const Document& doc, int transform_node);
enum class Edge { Low, Center, High };
std::optional<Box> node_bounds(const Document& doc, int transform_node, int frame);
// Of all of them together.
std::optional<Box> node_bounds(const Document& doc, std::span<const int> nodes, int frame);
// Lines up each node with the shared bounds of all of them.
Document aligned_nodes(const Document& doc, std::span<const int> nodes, int frame, int axis, Edge edge);
// Drops or lifts each node until it touches z = 0.
Document grounded_nodes(const Document& doc, std::span<const int> nodes, int frame);
Document moved_nodes(const Document& doc, std::span<const int> nodes, int frame, Vec3i world_delta);
// The pivot is given in half voxels, as the middle of an odd number of them is not on the grid. Throws when the turn would take voxels off it.
Document turned_nodes(const Document& doc, std::span<const int> nodes, int frame, const Rotation& turn, Vec3i doubled_pivot);

const TransformNode& transform_node(const Document& doc, int id);
std::string node_name(const Document& doc, int id);
// Names of all nodes. Those without one are numbered.
std::map<int, std::string> node_labels(const Document& doc);

Document with_model(const Document& doc, int model, ModelPtr voxels);
Document with_model(const Document& doc, int model, VoxelModel voxels);
// Leaves out the models that nothing shows, but for one in an empty scene, and sorts the others by what `order` has for each.
Document with_used_models(Document doc, std::span<const std::pair<int, int>> order);
// Whether an object in there shares its voxels with another one.
bool are_linked(const Document& doc, std::span<const int> nodes);
// Gives every object in there voxels of its own.
Document with_own_voxels(const Document& doc, std::span<const int> nodes);
// Not when one of its objects has other voxels at other frames, which would shift.
bool can_resize_in_place(const Document& doc, int model);
// Swaps in a model of another size. Objects showing only this model move so that `new_cell` lands where `old_cell` was.
Document with_resized_model(const Document& doc, int model, VoxelModel voxels, Vec3i old_cell, Vec3i new_cell);
Document with_transform(const Document& doc, int node, int frame, const Transform& transform);
Document with_transform_key(const Document& doc, int node, int frame);
Document without_transform_key(const Document& doc, int node, int frame);
// Position keys at frame 0 and at these, and no others. Each node stands there as it does at frame 0.
Document with_position_keys(const Document& doc, std::span<const int> nodes, std::span<const int> frames);
Document with_model_key(const Document& doc, int node, int frame);
Document without_model_key(const Document& doc, int node, int frame);
// The object shows one of them after the other from frame 0 on, and nothing it had before. They have the size of those.
Document with_voxels_over_time(const Document& doc, int node, std::vector<VoxelModel> voxels);
Document with_name(const Document& doc, int node, const std::string& name);
Document with_visibility(Document doc, int node, bool visible);

struct Added {
    Document doc;
    int node = 0;
};
// Stands there in the scene at this frame, not turned.
Added add_instance(const Document& doc, VoxelModel voxels, Vec3i world_translation, int frame = 0);
// The copy stands apart by the offset in every frame. Directions are those of the given one.
Added duplicate_linked(const Document& doc, int node, int frame, Vec3i world_offset);
Added duplicate_unique(const Document& doc, int node, int frame, Vec3i world_offset);
Document remove_nodes(const Document& doc, std::span<const int> nodes);
// Without all that is not in it. It is visible then, also when it was hidden.
Document only_with(const Document& doc, int node);
Added group_nodes(const Document& doc, std::span<const int> nodes);
// Union: everything, and later objects win where they overlap. Subtract: the first without the others. Intersect: what all share, in the
// colors of the first. Exclude: what belongs to exactly one.
enum class Boolean { Union, Subtract, Intersect, Exclude };
// What there is to combine: the nodes, or what is in them when there is only a group.
std::vector<int> parts_of(const Document& doc, std::span<const int> nodes);
// Replaces the nodes with one object made of what they show at this frame. It has the name of the first and all their tags.
Added combined_nodes(const Document& doc, std::span<const int> nodes, int frame, Boolean how);
// Nothing moves, in any frame. What was in the group takes over its tags.
Document ungroup(const Document& doc, int node);
// Adds another scene as one group. Colors are matched, then given free palette entries, then approximated.
Document with_scene(const Document& doc, const Document& other, const std::string& name);

}  // namespace vxl
