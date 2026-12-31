#include "scene.hpp"

#include <algorithm>
#include <charconv>
#include <array>
#include <set>

#include "colors.hpp"
#include "edit_ops.hpp"
#include "errors.hpp"
#include "tags.hpp"

namespace vxl {
namespace {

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

constexpr const char* kRateKey = "_vxl_rate";

// Which key counts at a frame. Keys are sorted.
template <typename Key>
size_t latest(const std::vector<Key>& keys, int frame) {
    size_t i = 0;
    while (i + 1 < keys.size() && keys[i + 1].frame <= frame) ++i;
    return i;
}

Transform transform_above(const Document& doc, const Parents& parents, int node, int frame) {
    Transform world;
    for (auto up = parents.find(node); up != parents.end(); up = parents.find(up->second)) world = compose(key_at(transform_node(doc, up->second), frame).transform, world);
    return world;
}

void visit(const Document& doc, int id, const Transform& parent, bool visible, int frame, std::vector<Instance>& out) {
    const TransformNode& t = transform_node(doc, id);
    const Transform world = compose(parent, key_at(t, frame).transform);
    const bool shown = visible && !is_hidden(t.attributes);
    const SceneNode& child = doc.nodes.at(t.child);
    if (const auto* group = std::get_if<GroupNode>(&child)) {
        for (const int c : group->children) visit(doc, c, world, shown, frame, out);
        return;
    }
    const auto& shape = std::get<ShapeNode>(child);
    out.push_back({id, shape.keys[latest(shape.keys, frame)].model, world, shown});
}

int clone_subtree(Document& doc, int id) {
    SceneNode copy = doc.nodes.at(id);
    const int new_id = next_node_id(doc);
    doc.nodes[new_id] = copy;
    if (auto* t = std::get_if<TransformNode>(&copy)) {
        t->child = clone_subtree(doc, t->child);
    } else if (auto* g = std::get_if<GroupNode>(&copy)) {
        for (int& c : g->children) c = clone_subtree(doc, c);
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

Document without_unused_models(Document doc) {
    const std::vector<std::pair<int, int>> as_they_are(doc.models.size());
    return with_used_models(std::move(doc), as_they_are);
}

GroupNode& parent_ref(Document& doc, int transform) {
    const auto parent = parent_group(doc, transform);
    if (!parent) throw SceneError("scene node " + std::to_string(transform) + " has no parent group");
    return node_ref<GroupNode>(doc, *parent);
}

// How many objects use each model.
std::vector<int> shapes_by_model(const Document& doc) {
    std::vector<int> uses(doc.models.size());
    for (const auto& [id, node] : doc.nodes)
        if (const auto* shape = std::get_if<ShapeNode>(&node)) {
            std::set<int> own;
            for (const ModelKey& k : shape->keys) own.insert(k.model);
            for (const int m : own) ++uses[static_cast<size_t>(m)];
        }
    return uses;
}

void shift(Document& doc, const Parents& parents, int node, int frame, Vec3i world_delta) {
    // Still beyond the limits, but without an overflow.
    constexpr Vec3i kFar = Vec3i{1, 1, 1} * (4 * kMaxPosition);
    const Vec3i delta = transform_above(doc, parents, node, frame).rotation.transposed() * clamp(world_delta, -kFar, kFar);
    std::vector<TransformKey>& keys = node_ref<TransformNode>(doc, node).keys;
    Vec3i& translation = keys[latest(keys, frame)].transform.translation;
    translation = translation + delta;
}

std::optional<Box> bounds_of(const Document& doc, const Parents& parents, int node, int frame) {
    std::vector<Instance> instances;
    visit(doc, node, transform_above(doc, parents, node, frame), true, frame, instances);
    std::optional<Box> out;
    for (const Instance& i : instances) out = joined(out, instance_bounds(doc, i));
    return out;
}

// Adds a key at the frame, equal to the one that counts there. Returns nullptr when there is one already.
template <typename Key>
Key* add_key(std::vector<Key>& keys, int frame) {
    if (frame < 0 || frame > kMaxFrame) throw InvalidArgument("frame out of range: " + std::to_string(frame));
    const size_t before = latest(keys, frame);
    if (keys[before].frame == frame) return nullptr;
    Key key = keys[before];
    key.frame = frame;
    const auto place = std::upper_bound(keys.begin(), keys.end(), frame, [](int f, const Key& k) { return f < k.frame; });
    return &*keys.insert(place, std::move(key));
}

}  // namespace

const TransformNode& transform_node(const Document& doc, int id) {
    const auto it = doc.nodes.find(id);
    const TransformNode* t = it == doc.nodes.end() ? nullptr : std::get_if<TransformNode>(&it->second);
    if (!t) throw SceneError("no transform node " + std::to_string(id));
    return *t;
}

const TransformKey& key_at(const TransformNode& node, int frame) { return node.keys[latest(node.keys, frame)]; }

const GroupNode& root_group(const Document& doc) {
    const auto* group = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, kRootNode).child));
    if (!group) throw SceneError("the scene has no root group");
    return *group;
}

int next_node_id(const Document& doc) { return doc.nodes.empty() ? 0 : doc.nodes.rbegin()->first + 1; }

bool is_hidden(const Dict& attributes) {
    const auto it = attributes.find("_hidden");
    return it != attributes.end() && it->second == "1";
}

Document within_limits(Document doc) {
    if (const auto problem = beyond_limits(doc)) throw SceneError(*problem);
    return doc;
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

std::set<int> key_frames(const Document& doc) {
    std::set<int> out{0};
    for (const auto& [id, node] : doc.nodes) {
        if (const auto* t = std::get_if<TransformNode>(&node))
            for (const TransformKey& k : t->keys) out.insert(k.frame);
        if (const auto* s = std::get_if<ShapeNode>(&node))
            for (const ModelKey& k : s->keys) out.insert(k.frame);
    }
    return out;
}

int frame_rate(const Document& doc) {
    const Dict& attributes = transform_node(doc, kRootNode).attributes;
    const auto it = attributes.find(kRateKey);
    if (it == attributes.end()) return kUsualRate;
    const char *first = it->second.data(), *last = first + it->second.size();
    int rate = 0;
    const auto [end, problem] = std::from_chars(first, last, rate);
    if (problem != std::errc{} || end != last || rate < 1 || rate > kHighestRate) throw SceneError("unreadable speed of the animation");
    return rate;
}

int frame_at(const Document& doc, int picture, int pictures_per_second) {
    return static_cast<int>(int64_t{picture} * frame_rate(doc) / pictures_per_second % (last_frame(doc) + 1));
}

int in_whole_loops(const Document& doc, int pictures, int pictures_per_second) {
    const int64_t rate = frame_rate(doc), loop = int64_t{last_frame(doc) + 1} * pictures_per_second;  // `rate` pictures of it take a frame
    if (last_frame(doc) == 0) return pictures;
    const int64_t loops = std::max<int64_t>(std::llround(static_cast<double>(pictures * rate) / static_cast<double>(loop)), 1);
    return static_cast<int>(std::max<int64_t>(loops * loop / rate, 2));
}

Document with_frame_rate(Document doc, int rate) {
    if (rate < 1 || rate > kHighestRate) throw InvalidArgument("the speed of an animation must be 1 to " + std::to_string(kHighestRate) + " frames per second");
    std::get<TransformNode>(doc.nodes.at(kRootNode)).attributes[kRateKey] = std::to_string(rate);
    return doc;
}

std::optional<int> parent_group(const Document& doc, int transform) {
    for (const auto& [id, node] : doc.nodes)
        if (const auto* g = std::get_if<GroupNode>(&node))
            if (std::find(g->children.begin(), g->children.end(), transform) != g->children.end()) return id;
    return std::nullopt;
}

std::optional<int> parent_node(const Document& doc, int transform) {
    const auto group = parent_group(doc, transform);
    for (const auto& [id, node] : doc.nodes)
        if (const auto* t = std::get_if<TransformNode>(&node); t && t->child == group) return id;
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

Box world_box(const Instance& instance, Vec3i model_size, const Box& cells) {
    return box_between(world_cell(instance, model_size, cells.lo), world_cell(instance, model_size, cells.hi - Vec3i{1, 1, 1}));
}

Box instance_bounds(const Document& doc, const Instance& instance) {
    const VoxelModel& model = model_at(doc, instance.model);
    return world_box(instance, model.size(), model.box());
}

std::optional<InstanceHit> pick_instance(const Document& doc, std::span<const Instance> instances, const Ray& ray) {
    std::optional<InstanceHit> best;
    for (const Instance& i : instances) {
        if (!i.visible) continue;
        const VoxelModel& model = model_at(doc, i.model);
        const auto hit = raycast(model, model_ray(i, model.size(), ray));
        if (hit && (!best || hit->distance < best->voxel.distance)) best = InstanceHit{i, *hit};
    }
    return best;
}

Transform parent_transform(const Document& doc, int node, int frame) { return transform_above(doc, parents_of(doc), node, frame); }

Parents parents_of(const Document& doc) {
    Parents out;
    for (const auto& [id, node] : doc.nodes)
        if (const auto* t = std::get_if<TransformNode>(&node))
            if (const auto* group = std::get_if<GroupNode>(&doc.nodes.at(t->child)))
                for (const int c : group->children) out[c] = id;
    return out;
}

int top_level_node(const Parents& parents, int node) {
    for (auto up = parents.find(node); up != parents.end() && up->second != kRootNode; up = parents.find(node)) node = up->second;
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

Document moved_nodes(const Document& doc, std::span<const int> nodes, int frame, Vec3i world_delta) {
    const Parents parents = parents_of(doc);
    Document d = doc;
    for (const int n : nodes) shift(d, parents, n, frame, world_delta);
    return within_limits(std::move(d));
}

Document turned_nodes(const Document& doc, std::span<const int> nodes, int frame, const Rotation& turn, Vec3i doubled_pivot) {
    const Parents parents = parents_of(doc);
    Document d = doc;
    for (const int n : nodes) {
        const Transform parent = transform_above(d, parents, n, frame);
        std::vector<TransformKey>& keys = node_ref<TransformNode>(d, n).keys;
        Transform& own = keys[latest(keys, frame)].transform;
        const Transform world = compose(parent, own);
        const Vec3i at = turn * (world.translation * 2 - doubled_pivot) + doubled_pivot;
        if ((at.x | at.y | at.z) & 1) throw InvalidArgument("a turn around there would take the voxels off the grid");
        own = compose(inverse(parent), {turn * world.rotation, {at.x / 2, at.y / 2, at.z / 2}});
    }
    return within_limits(std::move(d));
}

std::string node_name(const Document& doc, int id) {
    const Dict& a = transform_node(doc, id).attributes;
    const auto it = a.find("_name");
    return it == a.end() ? std::string{} : it->second;
}

std::map<int, std::string> node_labels(const Document& doc) {
    std::map<int, std::string> out;
    int objects = 0, groups = 0;
    const auto visit = [&](const auto& self, const GroupNode& parent) -> void {
        for (const int node : parent.children) {
            const auto* group = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, node).child));
            const std::string name = node_name(doc, node), standard = group ? "Group " + std::to_string(++groups) : "Object " + std::to_string(++objects);
            out[node] = name.empty() ? standard : name;
            if (group) self(self, *group);
        }
    };
    visit(visit, root_group(doc));
    return out;
}

Document with_model(const Document& doc, int model, ModelPtr voxels) {
    Document d = doc;
    d.models.at(static_cast<size_t>(model)) = std::move(voxels);
    return d;
}
Document with_model(const Document& doc, int model, VoxelModel voxels) { return with_model(doc, model, std::make_shared<VoxelModel>(std::move(voxels))); }

Document with_used_models(Document doc, std::span<const std::pair<int, int>> order) {
    std::vector<bool> used(doc.models.size());
    for (const auto& [id, node] : doc.nodes)
        if (const auto* s = std::get_if<ShapeNode>(&node))
            for (const ModelKey& k : s->keys) used[static_cast<size_t>(k.model)] = true;
    std::vector<size_t> kept;
    for (size_t i = 0; i < used.size(); ++i)
        if (used[i]) kept.push_back(i);
    if (kept.empty()) kept.push_back(0);
    std::stable_sort(kept.begin(), kept.end(), [&](size_t a, size_t b) { return order[a] < order[b]; });
    std::vector<int> renamed(used.size());
    std::vector<ModelPtr> models;
    for (const size_t i : kept) {
        renamed[i] = static_cast<int>(models.size());
        models.push_back(doc.models[i]);
    }
    doc.models = std::move(models);
    for (auto& [id, node] : doc.nodes)
        if (auto* s = std::get_if<ShapeNode>(&node))
            for (ModelKey& k : s->keys) k.model = renamed[static_cast<size_t>(k.model)];
    return doc;
}

bool are_linked(const Document& doc, std::span<const int> nodes) {
    const std::vector<int> uses = shapes_by_model(doc);
    return std::any_of(nodes.begin(), nodes.end(), [&](int node) {
        const std::vector<int> leaves = leaf_nodes(doc, node);
        return std::any_of(leaves.begin(), leaves.end(), [&](int leaf) {
            const std::vector<ModelKey>& keys = std::get<ShapeNode>(doc.nodes.at(transform_node(doc, leaf).child)).keys;
            return std::any_of(keys.begin(), keys.end(), [&](const ModelKey& k) { return uses[static_cast<size_t>(k.model)] > 1; });
        });
    });
}

Document with_own_voxels(const Document& doc, std::span<const int> nodes) {
    Document d = doc;
    std::vector<int> uses = shapes_by_model(doc);
    for (const int node : nodes)
        for (const int leaf : leaf_nodes(doc, node)) {
            std::map<int, int> own;
            for (ModelKey& k : node_ref<ShapeNode>(d, transform_node(d, leaf).child).keys) {
                const auto [it, added] = own.try_emplace(k.model, k.model);
                if (added && uses[static_cast<size_t>(k.model)] > 1) {
                    --uses[static_cast<size_t>(k.model)];
                    it->second = static_cast<int>(d.models.size());
                    d.models.push_back(d.models[static_cast<size_t>(k.model)]);
                }
                k.model = it->second;
            }
        }
    return d;
}

bool can_resize_in_place(const Document& doc, int model) {
    return std::none_of(doc.nodes.begin(), doc.nodes.end(), [&](const auto& entry) {
        const auto* shape = std::get_if<ShapeNode>(&entry.second);
        const auto uses = [&](const ModelKey& k) { return k.model == model; };
        return shape && std::any_of(shape->keys.begin(), shape->keys.end(), uses) && !std::all_of(shape->keys.begin(), shape->keys.end(), uses);
    });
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
    return within_limits(std::move(d));
}

Document with_transform(const Document& doc, int node, int frame, const Transform& transform) {
    Document d = doc;
    std::vector<TransformKey>& keys = node_ref<TransformNode>(d, node).keys;
    keys[latest(keys, frame)].transform = transform;
    return within_limits(std::move(d));
}

Document with_transform_key(const Document& doc, int node, int frame) {
    Document d = doc;
    add_key(node_ref<TransformNode>(d, node).keys, frame);
    return d;
}

Document without_transform_key(const Document& doc, int node, int frame) {
    Document d = doc;
    auto& t = node_ref<TransformNode>(d, node);
    if (t.keys.size() > 1) std::erase_if(t.keys, [&](const TransformKey& k) { return k.frame == frame; });
    return d;
}

Document with_position_keys(const Document& doc, std::span<const int> nodes, std::span<const int> frames) {
    Document d = doc;
    for (const int node : nodes) {
        std::vector<TransformKey>& keys = node_ref<TransformNode>(d, node).keys;
        TransformKey still = keys[latest(keys, 0)];
        still.frame = 0;
        keys = {std::move(still)};
        for (const int frame : frames) add_key(keys, frame);
    }
    return d;
}

Document with_model_key(const Document& doc, int node, int frame) {
    Document d = doc;
    if (ModelKey* key = add_key(node_ref<ShapeNode>(d, transform_node(d, node).child).keys, frame)) {
        d.models.push_back(d.models[static_cast<size_t>(key->model)]);
        key->model = static_cast<int>(d.models.size()) - 1;
    }
    return d;
}

Document without_model_key(const Document& doc, int node, int frame) {
    Document d = doc;
    std::vector<ModelKey>& keys = node_ref<ShapeNode>(d, transform_node(d, node).child).keys;
    if (keys.size() > 1) std::erase_if(keys, [&](const ModelKey& k) { return k.frame == frame; });
    return without_unused_models(std::move(d));
}

Document with_voxels_over_time(const Document& doc, int node, std::vector<VoxelModel> voxels) {
    if (voxels.empty()) throw InvalidArgument("there are no voxels to show");
    Document d = doc;
    std::vector<ModelKey>& keys = node_ref<ShapeNode>(d, transform_node(d, node).child).keys;
    keys.clear();
    for (VoxelModel& v : voxels) {
        keys.push_back({static_cast<int>(keys.size()), static_cast<int>(d.models.size()), {}});
        d.models.push_back(std::make_shared<const VoxelModel>(std::move(v)));
    }
    return without_unused_models(std::move(d));
}

Document with_name(const Document& doc, int node, const std::string& name) {
    Document d = doc;
    Dict& a = node_ref<TransformNode>(d, node).attributes;
    if (name.empty()) a.erase("_name");
    else a["_name"] = name;
    return d;
}

Document with_visibility(Document doc, int node, bool visible) {
    set_flag(node_ref<TransformNode>(doc, node).attributes, "_hidden", !visible);
    return doc;
}

Added add_instance(const Document& doc, VoxelModel voxels, Vec3i world_translation, int frame) {
    Added r{doc, next_node_id(doc)};
    node_ref<GroupNode>(r.doc, transform_node(r.doc, kRootNode).child).children.push_back(r.node);
    TransformNode t;
    t.child = r.node + 1;
    t.keys[0].transform = compose(inverse(key_at(transform_node(doc, kRootNode), frame).transform), {{}, world_translation});
    r.doc.models.push_back(std::make_shared<VoxelModel>(std::move(voxels)));
    r.doc.nodes[r.node] = t;
    r.doc.nodes[r.node + 1] = ShapeNode{{}, {ModelKey{0, static_cast<int>(r.doc.models.size()) - 1, {}}}};
    r.doc = within_limits(std::move(r.doc));
    return r;
}

Added duplicate_linked(const Document& doc, int node, int frame, Vec3i world_offset) {
    Added r{doc, 0};
    r.node = clone_subtree(r.doc, node);
    const Vec3i offset = parent_transform(doc, node, frame).rotation.transposed() * world_offset;
    for (TransformKey& k : node_ref<TransformNode>(r.doc, r.node).keys) k.transform.translation = k.transform.translation + offset;
    parent_ref(r.doc, node).children.push_back(r.node);
    r.doc = within_limits(std::move(r.doc));
    return r;
}
Added duplicate_unique(const Document& doc, int node, int frame, Vec3i world_offset) {
    Added r = duplicate_linked(doc, node, frame, world_offset);
    r.doc = with_own_voxels(r.doc, std::array{r.node});
    return r;
}

Document remove_nodes(const Document& doc, std::span<const int> nodes) {
    Document d = doc;
    for (const int id : nodes) {
        std::erase(parent_ref(d, id).children, id);
        erase_subtree(d, id);
    }
    return without_unused_models(std::move(d));
}

Document only_with(const Document& doc, int node) {
    Document d = doc;
    std::vector<int> others;
    for (std::optional<int> at = node; at; at = parent_node(doc, *at)) {
        d = with_visibility(std::move(d), *at, true);
        if (const auto group = parent_group(doc, *at))
            std::ranges::copy_if(std::get<GroupNode>(doc.nodes.at(*group)).children, std::back_inserter(others), [&](int n) { return n != *at; });
    }
    return remove_nodes(d, others);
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
    r.doc = within_limits(std::move(r.doc));
    return r;
}

Document ungroup(const Document& doc, int node) {
    const TransformNode outer = transform_node(doc, node);
    Document d = doc;
    const GroupNode group = node_ref<GroupNode>(d, outer.child);
    GroupNode& siblings = parent_ref(d, node);
    std::erase(siblings.children, node);
    const bool hidden = is_hidden(outer.attributes);
    for (const int c : group.children) {
        siblings.children.push_back(c);
        auto& child = node_ref<TransformNode>(d, c);
        if (hidden) set_flag(child.attributes, "_hidden", true);
        for (const TransformKey& k : outer.keys) add_key(child.keys, k.frame);
        for (TransformKey& k : child.keys) k.transform = compose(key_at(outer, k.frame).transform, k.transform);
    }
    d.nodes.erase(outer.child);
    d.nodes.erase(node);
    return with_tags(std::move(d), group.children, tags_of(doc, node));
}

std::optional<Box> node_bounds(const Document& doc, int node, int frame) { return bounds_of(doc, parents_of(doc), node, frame); }

std::optional<Box> node_bounds(const Document& doc, std::span<const int> nodes, int frame) {
    const Parents parents = parents_of(doc);
    std::optional<Box> out;
    for (const int n : nodes)
        if (const auto b = bounds_of(doc, parents, n, frame)) out = joined(out, *b);
    return out;
}

Document aligned_nodes(const Document& doc, std::span<const int> nodes, int frame, int axis, Edge edge) {
    const Parents parents = parents_of(doc);
    std::vector<std::optional<Box>> boxes;
    std::optional<Box> all;
    for (const int n : nodes)
        if (const auto& b = boxes.emplace_back(bounds_of(doc, parents, n, frame))) all = joined(all, *b);
    Document out = doc;
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (!boxes[i]) continue;
        const int low = all->lo[axis] - boxes[i]->lo[axis], high = all->hi[axis] - boxes[i]->hi[axis];
        // Shifting right rounds down, on both sides of zero.
        shift(out, parents, nodes[i], frame, unit_axis(axis) * (edge == Edge::Low ? low : (edge == Edge::High ? high : (low + high) >> 1)));
    }
    return within_limits(std::move(out));
}

Document grounded_nodes(const Document& doc, std::span<const int> nodes, int frame) {
    const Parents parents = parents_of(doc);
    Document out = doc;
    for (const int n : nodes)
        if (const auto b = bounds_of(doc, parents, n, frame)) shift(out, parents, n, frame, {0, 0, -b->lo.z});
    return within_limits(std::move(out));
}

std::vector<int> parts_of(const Document& doc, std::span<const int> nodes) {
    if (nodes.size() == 1)
        if (const auto* group = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, nodes.front()).child))) return group->children;
    return {nodes.begin(), nodes.end()};
}

Added combined_nodes(const Document& doc, std::span<const int> nodes, int frame, Boolean how) {
    const std::vector<int> parts = parts_of(doc, nodes);
    if (parts.empty()) throw SceneError("there is nothing to combine");
    std::map<int, size_t> part_of;  // by leaf, from 1
    for (size_t i = 0; i < parts.size(); ++i)
        for (const int leaf : leaf_nodes(doc, parts[i])) part_of[leaf] = i + 1;

    std::vector<Instance> shown;
    std::optional<Box> room;
    const bool inside_first = how == Boolean::Subtract || how == Boolean::Intersect;
    for (const Instance& i : flatten(doc, frame)) {
        const auto part = part_of.find(i.node);
        if (!i.visible || part == part_of.end()) continue;
        shown.push_back(i);
        if (!inside_first || part->second == 1) room = joined(room, instance_bounds(doc, i));
    }
    if (!room) throw SceneError(inside_first ? "the first object is hidden or empty" : "there is nothing visible to combine");
    const Vec3i size = room->size();
    const auto add = [&](VoxelModel& to, const Instance& i) {
        const VoxelModel& m = model_at(doc, i.model);
        CellWriter write(to);
        for_each_voxel(m, [&](Vec3i p, uint8_t color) {
            if (const Vec3i cell = world_cell(i, m.size(), p) - room->lo; to.contains(cell)) write.set(cell, color);
        });
    };
    VoxelModel result(size);
    if (how == Boolean::Union) {
        for (const Instance& i : shown) add(result, i);
    } else {
        VoxelModel covered(size);
        for (size_t part = 1; part <= parts.size(); ++part) {
            VoxelModel own(size);
            for (const Instance& i : shown)
                if (part_of.at(i.node) == part) add(own, i);
            if (part == 1) result = covered = own;
            else if (how == Boolean::Subtract) result = without_marked(result, own);
            else if (how == Boolean::Intersect) result = with_marked(VoxelModel(size), result, own, [](uint8_t c) { return c; });
            else {
                result = without_marked(pasted(result, {{}, without_marked(own, covered)}), with_marked(VoxelModel(size), own, covered, [](uint8_t c) { return c; }));
                covered = pasted(covered, {{}, own});
            }
        }
    }
    if (how != Boolean::Union && !content_bounds(result)) throw SceneError("nothing would be left");

    Added r = add_instance(doc, std::move(result), room->lo + size / 2, frame);
    r.doc = with_name(r.doc, r.node, node_name(doc, nodes.front()));
    std::vector<std::string> tags;
    const auto collect = [&](const auto& self, int node) -> void {
        const std::vector<std::string> own = tags_of(doc, node);
        tags.insert(tags.end(), own.begin(), own.end());
        if (const auto* group = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, node).child)))
            for (const int c : group->children) self(self, c);
    };
    for (const int n : nodes) collect(collect, n);
    r.doc = remove_nodes(with_tags(std::move(r.doc), std::array{r.node}, tags), nodes);
    return r;
}

Document with_scene(const Document& doc, const Document& other, const std::string& name) {
    std::array<bool, 256> taken = used_colors(doc);
    const std::array<bool, 256> needed = used_colors(other);
    Document out = doc;
    Materials materials = *doc.materials;
    std::array<uint8_t, 256> map{};
    const auto same_look = [&](size_t mine, size_t theirs) {
        const Rgba a = out.palette[mine], b = other.palette[theirs];
        return a.r == b.r && a.g == b.g && a.b == b.b && materials[mine] == (*other.materials)[theirs];
    };
    std::vector<size_t> unmatched;
    for (size_t i = 1; i < 256; ++i) {
        if (!needed[i]) continue;
        size_t match = 1;
        while (match < 256 && !same_look(match, i)) ++match;
        if (match == 256) unmatched.push_back(i);
        else map[i] = static_cast<uint8_t>(match), taken[match] = true;
    }
    size_t free_slot = 255;
    for (const size_t i : unmatched) {
        while (free_slot > 0 && taken[free_slot]) --free_slot;
        if (free_slot == 0) {
            map[i] = nearest_color(out.palette, other.palette[i]);
            continue;
        }
        out.palette[free_slot] = other.palette[i];
        materials[free_slot] = (*other.materials)[i];
        map[i] = static_cast<uint8_t>(free_slot);
        taken[free_slot] = true;
    }

    out.materials = std::make_shared<Materials>(std::move(materials));

    const int first_model = static_cast<int>(out.models.size());
    for (const ModelPtr& m : other.models) out.models.push_back(std::make_shared<VoxelModel>(remapped(*m, map)));
    const int first_node = next_node_id(out);
    for (const auto& [id, node] : other.nodes) {
        SceneNode copy = node;
        if (auto* t = std::get_if<TransformNode>(&copy)) t->child += first_node;
        if (auto* g = std::get_if<GroupNode>(&copy))
            for (int& c : g->children) c += first_node;
        if (auto* s = std::get_if<ShapeNode>(&copy))
            for (ModelKey& k : s->keys) k.model += first_model;
        out.nodes[id + first_node] = std::move(copy);
    }
    std::get<GroupNode>(out.nodes.at(transform_node(out, kRootNode).child)).children.push_back(kRootNode + first_node);
    return within_limits(with_name(out, kRootNode + first_node, name));
}

}  // namespace vxl
