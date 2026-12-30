#include "scene.hpp"

#include <algorithm>
#include <limits>

namespace vxl {
namespace {

bool is_hidden(const Dict& attributes) {
    const auto it = attributes.find("_hidden");
    return it != attributes.end() && it->second == "1";
}

const Layer* find_layer(const Document& doc, int id) {
    const auto it = std::find_if(doc.layers.begin(), doc.layers.end(), [&](const Layer& l) { return l.id == id; });
    return it == doc.layers.end() ? nullptr : &*it;
}

template <typename Node>
Node& node_ref(Document& doc, int id) {
    const auto it = doc.nodes.find(id);
    Node* node = it == doc.nodes.end() ? nullptr : std::get_if<Node>(&it->second);
    if (!node) throw SceneError("scene node " + std::to_string(id) + " is missing or has another type");
    return *node;
}

void set_flag(Dict& d, const std::string& key, bool on) {
    if (on) d[key] = "1";
    else d.erase(key);
}

int next_node_id(const Document& doc) { return doc.nodes.empty() ? 0 : doc.nodes.rbegin()->first + 1; }

void visit(const Document& doc, int id, const Transform& parent, bool visible, int frame, std::vector<Instance>& out) {
    const TransformNode& t = transform_node(doc, id);
    const Transform world = compose(parent, key_at(t, frame).transform);
    const Layer* layer = find_layer(doc, t.layer);
    const bool shown = visible && !is_hidden(t.attributes) && !(layer && is_hidden(layer->attributes));
    const SceneNode& child = doc.nodes.at(t.child);
    if (const auto* group = std::get_if<GroupNode>(&child)) {
        for (const int c : group->children) visit(doc, c, world, shown, frame, out);
        return;
    }
    const auto& shape = std::get<ShapeNode>(child);
    const ModelKey* key = &shape.keys.front();
    for (const ModelKey& k : shape.keys)
        if (k.frame <= frame && k.frame >= key->frame) key = &k;
    out.push_back({id, key->model, world, shown});
}

int clone_subtree(Document& doc, int id, bool unique_models) {
    SceneNode copy = doc.nodes.at(id);
    const int new_id = next_node_id(doc);
    doc.nodes[new_id] = copy;
    if (auto* t = std::get_if<TransformNode>(&copy)) {
        t->child = clone_subtree(doc, t->child, unique_models);
    } else if (auto* g = std::get_if<GroupNode>(&copy)) {
        for (int& c : g->children) c = clone_subtree(doc, c, unique_models);
    } else if (unique_models) {
        for (ModelKey& k : std::get<ShapeNode>(copy).keys) {
            doc.models.push_back(doc.models[static_cast<size_t>(k.model)]);
            k.model = static_cast<int>(doc.models.size()) - 1;
        }
    }
    doc.nodes[new_id] = std::move(copy);
    return new_id;
}

void erase_subtree(Document& doc, int id) {
    const SceneNode node = doc.nodes.at(id);
    doc.nodes.erase(id);
    if (const auto* t = std::get_if<TransformNode>(&node)) erase_subtree(doc, t->child);
    else if (const auto* g = std::get_if<GroupNode>(&node))
        for (const int c : g->children) erase_subtree(doc, c);
}

void drop_unused_models(Document& doc) {
    std::vector<int> remap(doc.models.size(), -1);
    for (const auto& [id, node] : doc.nodes)
        if (const auto* s = std::get_if<ShapeNode>(&node))
            for (const ModelKey& k : s->keys) remap[static_cast<size_t>(k.model)] = 0;
    std::vector<ModelPtr> kept;
    for (size_t i = 0; i < doc.models.size(); ++i)
        if (remap[i] == 0) {
            remap[i] = static_cast<int>(kept.size());
            kept.push_back(doc.models[i]);
        }
    if (kept.empty()) kept.push_back(doc.models.front());
    doc.models = std::move(kept);
    for (auto& [id, node] : doc.nodes)
        if (auto* s = std::get_if<ShapeNode>(&node))
            for (ModelKey& k : s->keys) k.model = remap[static_cast<size_t>(k.model)];
}

GroupNode& parent_ref(Document& doc, int transform) {
    const auto parent = parent_group(doc, transform);
    if (!parent) throw SceneError("scene node " + std::to_string(transform) + " has no parent group");
    return node_ref<GroupNode>(doc, *parent);
}

Added duplicate(const Document& doc, int node, Vec3i offset, bool unique_models) {
    Added r{doc, 0};
    r.node = clone_subtree(r.doc, node, unique_models);
    for (TransformKey& k : node_ref<TransformNode>(r.doc, r.node).keys) k.transform.translation = k.transform.translation + offset;
    parent_ref(r.doc, node).children.push_back(r.node);
    return r;
}

template <typename Key>
void sort_keys(std::vector<Key>& keys) {
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.frame < b.frame; });
}

}  // namespace

const TransformNode& transform_node(const Document& doc, int id) {
    const auto it = doc.nodes.find(id);
    const TransformNode* t = it == doc.nodes.end() ? nullptr : std::get_if<TransformNode>(&it->second);
    if (!t) throw SceneError("no transform node " + std::to_string(id));
    return *t;
}

const TransformKey& key_at(const TransformNode& node, int frame) {
    const TransformKey* best = &node.keys.front();
    for (const TransformKey& k : node.keys)
        if (k.frame <= frame && k.frame >= best->frame) best = &k;
    return *best;
}

std::vector<Instance> flatten(const Document& doc, int frame) {
    std::vector<Instance> out;
    visit(doc, kRootNode, {}, true, frame, out);
    return out;
}

int last_frame(const Document& doc) {
    int last = 0;
    for (const auto& [id, node] : doc.nodes) {
        if (const auto* t = std::get_if<TransformNode>(&node))
            for (const TransformKey& k : t->keys) last = std::max(last, k.frame);
        if (const auto* s = std::get_if<ShapeNode>(&node))
            for (const ModelKey& k : s->keys) last = std::max(last, k.frame);
    }
    return last;
}

std::optional<int> parent_group(const Document& doc, int transform) {
    for (const auto& [id, node] : doc.nodes)
        if (const auto* g = std::get_if<GroupNode>(&node))
            if (std::find(g->children.begin(), g->children.end(), transform) != g->children.end()) return id;
    return std::nullopt;
}

// The pivot is floor(size / 2). Doubled coordinates keep cell centers integral, and are always odd.
Vec3i world_cell(const Instance& instance, Vec3i model_size, Vec3i cell) {
    const Vec3i centered = cell * 2 + Vec3i{1, 1, 1} - (model_size / 2) * 2;
    const Vec3i world = instance.transform.rotation * centered + instance.transform.translation * 2;
    return {(world.x - 1) / 2, (world.y - 1) / 2, (world.z - 1) / 2};
}

Vec3i model_cell(const Instance& instance, Vec3i model_size, Vec3i world) {
    const Vec3i centered = instance.transform.rotation.transposed() * (world * 2 + Vec3i{1, 1, 1} - instance.transform.translation * 2);
    return (centered + (model_size / 2) * 2 - Vec3i{1, 1, 1}) / 2;
}

Ray model_ray(const Instance& instance, Vec3i model_size, const Ray& world) {
    const Rotation inverse = instance.transform.rotation.transposed();
    return {inverse * (world.origin - to_float(instance.transform.translation)) + to_float(model_size / 2), inverse * world.direction};
}

WorldBounds instance_bounds(const Document& doc, const Instance& instance) {
    const Vec3i size = doc.models[static_cast<size_t>(instance.model)]->size();
    const Vec3i a = world_cell(instance, size, {0, 0, 0}), b = world_cell(instance, size, size - Vec3i{1, 1, 1});
    return {min(a, b), max(a, b) + Vec3i{1, 1, 1}};
}

std::optional<InstanceHit> pick_instance(const Document& doc, std::span<const Instance> instances, const Ray& ray) {
    std::optional<InstanceHit> best;
    for (const Instance& i : instances) {
        if (!i.visible) continue;
        const VoxelModel& model = *doc.models[static_cast<size_t>(i.model)];
        const auto hit = raycast(model, model_ray(i, model.size(), ray));
        if (hit && (!best || hit->distance < best->voxel.distance)) best = InstanceHit{i, *hit};
    }
    return best;
}

Transform parent_transform(const Document& doc, int node, int frame) {
    Transform world;
    for (auto group = parent_group(doc, node); group; group = parent_group(doc, node)) {
        const auto owner = std::find_if(doc.nodes.begin(), doc.nodes.end(), [&](const auto& entry) {
            const auto* t = std::get_if<TransformNode>(&entry.second);
            return t && t->child == *group;
        });
        if (owner == doc.nodes.end()) break;
        node = owner->first;
        world = compose(key_at(std::get<TransformNode>(owner->second), frame).transform, world);
    }
    return world;
}

int top_level_node(const Document& doc, int node) {
    const int root_group = transform_node(doc, kRootNode).child;
    for (auto group = parent_group(doc, node); group && *group != root_group; group = parent_group(doc, node)) {
        for (const auto& [id, candidate] : doc.nodes)
            if (const auto* t = std::get_if<TransformNode>(&candidate); t && t->child == *group) node = id;
    }
    return node;
}

std::vector<int> leaf_nodes(const Document& doc, int node) {
    const auto* group = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, node).child));
    if (!group) return {node};
    std::vector<int> out;
    for (const int c : group->children) {
        const std::vector<int> below = leaf_nodes(doc, c);
        out.insert(out.end(), below.begin(), below.end());
    }
    return out;
}

Document moved_node(const Document& doc, int node, int frame, Vec3i world_delta) {
    const Transform parent = parent_transform(doc, node, frame);
    Transform t = key_at(transform_node(doc, node), frame).transform;
    t.translation = t.translation + parent.rotation.transposed() * world_delta;
    return with_transform(doc, node, frame, t);
}

Document turned_node(const Document& doc, int node, int frame, const Rotation& turn, Vec3i world_pivot) {
    const Transform parent = parent_transform(doc, node, frame);
    const Transform world = compose(parent, key_at(transform_node(doc, node), frame).transform);
    const Transform turned{turn * world.rotation, turn * (world.translation - world_pivot) + world_pivot};
    return with_transform(doc, node, frame, compose(inverse(parent), turned));
}

std::string node_name(const Document& doc, int id) {
    const Dict& a = transform_node(doc, id).attributes;
    const auto it = a.find("_name");
    return it == a.end() ? std::string{} : it->second;
}

Document with_model(const Document& doc, int model, VoxelModel voxels) {
    Document d = doc;
    d.models.at(static_cast<size_t>(model)) = std::make_shared<VoxelModel>(std::move(voxels));
    return d;
}

Document with_resized_model(const Document& doc, int model, VoxelModel voxels, Vec3i old_cell, Vec3i new_cell) {
    const Vec3i old_pivot = doc.models.at(static_cast<size_t>(model))->size() / 2;
    const Vec3i shift = (old_cell - old_pivot) - (new_cell - voxels.size() / 2);
    Document d = with_model(doc, model, std::move(voxels));
    for (auto& [id, node] : d.nodes) {
        auto* t = std::get_if<TransformNode>(&node);
        const auto* shape = t ? std::get_if<ShapeNode>(&d.nodes.at(t->child)) : nullptr;
        if (!shape || std::any_of(shape->keys.begin(), shape->keys.end(), [&](const ModelKey& k) { return k.model != model; })) continue;
        for (TransformKey& k : t->keys) k.transform.translation = k.transform.translation + k.transform.rotation * shift;
    }
    return d;
}

Document with_transform(const Document& doc, int node, int frame, const Transform& transform) {
    Document d = doc;
    auto& t = node_ref<TransformNode>(d, node);
    const int key_frame = key_at(t, frame).frame;
    for (TransformKey& k : t.keys)
        if (k.frame == key_frame) k.transform = transform;
    return d;
}

Document with_transform_key(const Document& doc, int node, int frame) {
    if (frame < 0) throw InvalidArgument("negative frame");
    Document d = doc;
    auto& t = node_ref<TransformNode>(d, node);
    TransformKey key = key_at(t, frame);
    if (key.frame == frame) return d;
    key.frame = frame;
    t.keys.push_back(std::move(key));
    sort_keys(t.keys);
    return d;
}

Document without_transform_key(const Document& doc, int node, int frame) {
    Document d = doc;
    auto& t = node_ref<TransformNode>(d, node);
    if (t.keys.size() > 1) std::erase_if(t.keys, [&](const TransformKey& k) { return k.frame == frame; });
    return d;
}

Document with_model_key(const Document& doc, int node, int frame) {
    if (frame < 0) throw InvalidArgument("negative frame");
    Document d = doc;
    auto& s = node_ref<ShapeNode>(d, transform_node(d, node).child);
    const ModelKey* source = &s.keys.front();
    for (const ModelKey& k : s.keys) {
        if (k.frame == frame) return d;
        if (k.frame <= frame && k.frame >= source->frame) source = &k;
    }
    ModelKey key = *source;
    key.frame = frame;
    d.models.push_back(d.models[static_cast<size_t>(key.model)]);
    key.model = static_cast<int>(d.models.size()) - 1;
    s.keys.push_back(std::move(key));
    sort_keys(s.keys);
    return d;
}

Document with_name(const Document& doc, int node, const std::string& name) {
    Document d = doc;
    Dict& a = node_ref<TransformNode>(d, node).attributes;
    if (name.empty()) a.erase("_name");
    else a["_name"] = name;
    return d;
}

Document with_visibility(const Document& doc, int node, bool visible) {
    Document d = doc;
    set_flag(node_ref<TransformNode>(d, node).attributes, "_hidden", !visible);
    return d;
}

Document with_layer(const Document& doc, int node, int layer) {
    if (!find_layer(doc, layer)) throw SceneError("no layer " + std::to_string(layer));
    Document d = doc;
    node_ref<TransformNode>(d, node).layer = layer;
    return d;
}

Document with_layer_visibility(const Document& doc, int layer, bool visible) {
    Document d = doc;
    for (Layer& l : d.layers)
        if (l.id == layer) set_flag(l.attributes, "_hidden", !visible);
    return d;
}

Document with_layer_name(const Document& doc, int layer, const std::string& name) {
    Document d = doc;
    for (Layer& l : d.layers)
        if (l.id == layer) l.attributes["_name"] = name;
    return d;
}

Added add_instance(const Document& doc, VoxelModel voxels, Vec3i translation) {
    Added r{doc, next_node_id(doc)};
    const auto& root = node_ref<TransformNode>(r.doc, kRootNode);
    const int group = root.child;
    node_ref<GroupNode>(r.doc, group).children.push_back(r.node);
    TransformNode t;
    t.child = r.node + 1;
    t.keys[0].transform.translation = translation;
    r.doc.models.push_back(std::make_shared<VoxelModel>(std::move(voxels)));
    r.doc.nodes[r.node] = t;
    r.doc.nodes[r.node + 1] = ShapeNode{{}, {ModelKey{0, static_cast<int>(r.doc.models.size()) - 1, {}}}};
    return r;
}

Added duplicate_linked(const Document& doc, int node, Vec3i offset) { return duplicate(doc, node, offset, false); }
Added duplicate_unique(const Document& doc, int node, Vec3i offset) { return duplicate(doc, node, offset, true); }

Document remove_nodes(const Document& doc, std::span<const int> nodes) {
    Document d = doc;
    for (const int id : nodes) {
        std::erase(parent_ref(d, id).children, id);
        erase_subtree(d, id);
    }
    drop_unused_models(d);
    return d;
}

Added group_nodes(const Document& doc, std::span<const int> nodes) {
    if (nodes.empty()) throw InvalidArgument("nothing to group");
    const auto parent = parent_group(doc, nodes.front());
    for (const int id : nodes)
        if (parent_group(doc, id) != parent) throw SceneError("grouped nodes must share a parent");
    Added r{doc, next_node_id(doc)};
    GroupNode& siblings = parent_ref(r.doc, nodes.front());
    for (const int id : nodes) std::erase(siblings.children, id);
    siblings.children.push_back(r.node);
    TransformNode t;
    t.child = r.node + 1;
    r.doc.nodes[r.node] = t;
    r.doc.nodes[r.node + 1] = GroupNode{{}, {nodes.begin(), nodes.end()}};
    return r;
}

Document ungroup(const Document& doc, int node) {
    Document d = doc;
    const TransformNode group_transform = transform_node(d, node);
    const GroupNode group = node_ref<GroupNode>(d, group_transform.child);
    GroupNode& siblings = parent_ref(d, node);
    std::erase(siblings.children, node);
    const Transform outer = group_transform.keys.front().transform;
    for (const int c : group.children) {
        siblings.children.push_back(c);
        for (TransformKey& k : node_ref<TransformNode>(d, c).keys) k.transform = compose(outer, k.transform);
    }
    d.nodes.erase(group_transform.child);
    d.nodes.erase(node);
    return d;
}

std::optional<WorldBounds> node_bounds(const Document& doc, int transform_node, int frame) {
    const std::vector<int> leaves = leaf_nodes(doc, transform_node);
    std::optional<WorldBounds> out;
    for (const Instance& i : flatten(doc, frame)) {
        if (std::find(leaves.begin(), leaves.end(), i.node) == leaves.end()) continue;
        const WorldBounds b = instance_bounds(doc, i);
        out = out ? WorldBounds{min(out->lo, b.lo), max(out->hi, b.hi)} : b;
    }
    return out;
}

Document aligned_nodes(const Document& doc, std::span<const int> nodes, int frame, int axis, Edge edge) {
    std::optional<WorldBounds> all;
    for (const int n : nodes)
        if (const auto b = node_bounds(doc, n, frame)) all = all ? WorldBounds{min(all->lo, b->lo), max(all->hi, b->hi)} : *b;
    Document out = doc;
    for (const int n : nodes) {
        const auto b = node_bounds(doc, n, frame);
        if (!b) continue;
        int delta = 0;
        if (edge == Edge::Low) delta = all->lo[axis] - b->lo[axis];
        if (edge == Edge::High) delta = all->hi[axis] - b->hi[axis];
        if (edge == Edge::Center) delta = static_cast<int>(std::floor(static_cast<float>(all->lo[axis] + all->hi[axis] - b->lo[axis] - b->hi[axis]) * 0.5f));
        out = moved_node(out, n, frame, unit_axis(axis) * delta);
    }
    return out;
}

Document grounded_nodes(const Document& doc, std::span<const int> nodes, int frame) {
    Document out = doc;
    for (const int n : nodes)
        if (const auto b = node_bounds(doc, n, frame)) out = moved_node(out, n, frame, {0, 0, -b->lo.z});
    return out;
}

Added merge_nodes(const Document& doc, std::span<const int> nodes, int frame) {
    std::vector<int> leaves;
    for (const int n : nodes)
        for (const int leaf : leaf_nodes(doc, n)) leaves.push_back(leaf);
    std::vector<Instance> parts;
    std::optional<WorldBounds> all;
    for (const Instance& i : flatten(doc, frame)) {
        if (!i.visible || std::find(leaves.begin(), leaves.end(), i.node) == leaves.end()) continue;
        const WorldBounds b = instance_bounds(doc, i);
        all = all ? WorldBounds{min(all->lo, b.lo), max(all->hi, b.hi)} : b;
        parts.push_back(i);
    }
    if (!all) throw SceneError("there is nothing visible to merge");
    const Vec3i size = all->hi - all->lo;
    if (std::max({size.x, size.y, size.z}) > kMaxModelSize) throw SceneError("the merged model would be larger than " + std::to_string(kMaxModelSize) + " voxels");
    VoxelModel merged(size);
    for (const Instance& i : parts) {
        const VoxelModel& m = *doc.models[static_cast<size_t>(i.model)];
        for_each_voxel(m, [&](Vec3i p, uint8_t c) { merged.set(world_cell(i, m.size(), p) - all->lo, c); });
    }
    Added r = add_instance(doc, std::move(merged), all->lo + size / 2);
    r.doc = remove_nodes(r.doc, nodes);
    return r;
}

}  // namespace vxl
