#pragma once

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "document.hpp"
#include "raycast.hpp"

namespace vxl {

struct Instance {
    int node = 0;  // transform node placing the shape
    int model = 0;
    Transform transform;
    bool visible = true;
};
struct WorldBounds {
    Vec3i lo, hi;  // hi is exclusive
};
struct InstanceHit {
    int node = 0;
    float distance = 0.0f;
};

std::vector<Instance> flatten(const Document& doc, int frame);
int last_frame(const Document& doc);
const TransformKey& key_at(const TransformNode& node, int frame);
std::optional<int> parent_group(const Document& doc, int transform_node);
Vec3i world_cell(const Instance& instance, Vec3i model_size, Vec3i cell);
WorldBounds instance_bounds(const Document& doc, const Instance& instance);
std::optional<InstanceHit> pick_instance(const Document& doc, int frame, const Ray& ray);

Transform parent_transform(const Document& doc, int transform_node, int frame);
// The ancestor directly under the root group, or the node itself.
int top_level_node(const Document& doc, int transform_node);
// Leaf instances below a node, itself included.
std::vector<int> leaf_nodes(const Document& doc, int transform_node);
Document moved_node(const Document& doc, int node, int frame, Vec3i world_delta);
Document turned_node(const Document& doc, int node, int frame, const Rotation& turn, Vec3i world_pivot);

const TransformNode& transform_node(const Document& doc, int id);
std::string node_name(const Document& doc, int id);

Document with_model(const Document& doc, int model, VoxelModel voxels);
Document with_transform(const Document& doc, int node, int frame, const Transform& transform);
Document with_transform_key(const Document& doc, int node, int frame);
Document without_transform_key(const Document& doc, int node, int frame);
Document with_model_key(const Document& doc, int node, int frame);
Document with_name(const Document& doc, int node, const std::string& name);
Document with_visibility(const Document& doc, int node, bool visible);
Document with_layer(const Document& doc, int node, int layer);
Document with_layer_visibility(const Document& doc, int layer, bool visible);
Document with_layer_name(const Document& doc, int layer, const std::string& name);

struct Added {
    Document doc;
    int node = 0;
};
Added add_instance(const Document& doc, VoxelModel voxels, Vec3i translation);
Added duplicate_linked(const Document& doc, int node, Vec3i offset);
Added duplicate_unique(const Document& doc, int node, Vec3i offset);
Document remove_nodes(const Document& doc, std::span<const int> nodes);
Added group_nodes(const Document& doc, std::span<const int> nodes);
Document ungroup(const Document& doc, int node);

}  // namespace vxl
