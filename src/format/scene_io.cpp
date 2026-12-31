#include "scene_io.hpp"

#include <limits>
#include <map>
#include <set>
#include <utility>

#include "limits.hpp"

namespace vxl {
namespace {

// Small enough that adding a few never overflows.
constexpr int kMaxNodeId = 1 << 24;

void validate_node(const Document& doc, int id, int depth, std::set<int>& seen) {
    // Tiles add two to large objects.
    if (depth > kMaxDepth + 2) throw VoxFormatError("scene graph too deep");
    const auto it = doc.nodes.find(id);
    if (it == doc.nodes.end()) throw VoxFormatError("missing scene node " + std::to_string(id));
    if (!seen.insert(id).second) throw VoxFormatError("scene node used twice: " + std::to_string(id));
    if (const auto* t = std::get_if<TransformNode>(&it->second)) {
        const auto child = doc.nodes.find(t->child);
        if (child != doc.nodes.end() && std::holds_alternative<TransformNode>(child->second))
            throw VoxFormatError("transform node cannot hold a transform: " + std::to_string(id));
        validate_node(doc, t->child, depth + 1, seen);
    } else if (const auto* g = std::get_if<GroupNode>(&it->second)) {
        for (const int child : g->children) {
            const auto found = doc.nodes.find(child);
            if (found != doc.nodes.end() && !std::holds_alternative<TransformNode>(found->second))
                throw VoxFormatError("group child must be a transform: " + std::to_string(child));
            validate_node(doc, child, depth + 1, seen);
        }
    } else {
        for (const ModelKey& key : std::get<ShapeNode>(it->second).keys)
            if (key.model < 0 || static_cast<size_t>(key.model) >= doc.models.size())
                throw VoxFormatError("shape uses missing model " + std::to_string(key.model));
    }
}

}  // namespace

int32_t SceneReader::count(int64_t min_element_bytes, std::string_view what) {
    const int32_t n = i32(what);
    if (n < 0 || n * min_element_bytes > static_cast<int64_t>(remaining()))
        throw VoxFormatError("bad count for " + std::string(what) + ": " + std::to_string(n));
    return n;
}

Dict SceneReader::dict(std::string_view what) {
    Dict d;
    const int32_t n = count(8, what);
    for (int32_t i = 0; i < n; ++i) {
        std::string key = string(what);
        d[std::move(key)] = string(what);
    }
    return d;
}

void SceneWriter::string(std::string_view s) {
    count(s.size());
    text(s);
}

void SceneWriter::dict(const Dict& d) {
    count(d.size());
    for (const auto& [k, v] : d) {
        string(k);
        string(v);
    }
}

int32_t SceneWriter::size_of(size_t n) {
    if (n > static_cast<size_t>(std::numeric_limits<int32_t>::max())) throw VoxFormatError("the scene is too large for the file");
    return static_cast<int32_t>(n);
}

uint8_t encode_rotation(const Rotation& r) {
    const auto column = [](Vec3i row) { return row.x != 0 ? 0 : (row.y != 0 ? 1 : 2); };
    const auto negative = [](Vec3i row) { return row.x + row.y + row.z < 0 ? 1 : 0; };
    return static_cast<uint8_t>(column(r.rows[0]) | column(r.rows[1]) << 2 | negative(r.rows[0]) << 4 |
                                negative(r.rows[1]) << 5 | negative(r.rows[2]) << 6);
}

Rotation decode_rotation(uint8_t bits) {
    const int c0 = bits & 3;
    const int c1 = (bits >> 2) & 3;
    if (c0 == 3 || c1 == 3 || c0 == c1) throw VoxFormatError("invalid rotation byte " + std::to_string(bits));
    const std::array<int, 3> columns{c0, c1, 3 - c0 - c1};
    Rotation r;
    for (size_t i = 0; i < 3; ++i) r.rows[i] = unit_axis(columns[i]) * ((bits >> (4 + i)) & 1 ? -1 : 1);
    return r;
}

void insert_node(Document& doc, int id, SceneNode node) {
    if (id < 0 || id > kMaxNodeId) throw VoxFormatError("node id out of range: " + std::to_string(id));
    if (!doc.nodes.emplace(id, std::move(node)).second) throw VoxFormatError("duplicate node id " + std::to_string(id));
}

void keep_reached_nodes(Document& doc) {
    std::set<int> seen;
    validate_node(doc, kRootNode, 0, seen);
    std::erase_if(doc.nodes, [&](const auto& entry) { return !seen.contains(entry.first); });
}

void give_root_a_group(Document& doc) {
    auto* root = std::get_if<TransformNode>(&doc.nodes.at(kRootNode));
    if (!root) throw VoxFormatError("the scene does not start with a transform node");
    if (std::holds_alternative<GroupNode>(doc.nodes.at(root->child))) return;
    const int group = doc.nodes.rbegin()->first + 1;
    TransformNode object;
    object.child = std::exchange(root->child, group);
    doc.nodes[group] = GroupNode{{}, {group + 1}};
    doc.nodes[group + 1] = object;
}

Document with_low_ids(Document doc) {
    if (doc.nodes.empty() || doc.nodes.rbegin()->first <= kMaxNodeId) return doc;
    std::map<int, int> numbers;
    for (const auto& [id, node] : doc.nodes) numbers.emplace(id, static_cast<int>(numbers.size()));
    std::map<int, SceneNode> nodes;
    for (auto& [id, node] : doc.nodes) {
        if (auto* t = std::get_if<TransformNode>(&node)) t->child = numbers.at(t->child);
        if (auto* g = std::get_if<GroupNode>(&node))
            for (int& c : g->children) c = numbers.at(c);
        nodes.emplace(numbers.at(id), std::move(node));
    }
    doc.nodes = std::move(nodes);
    return doc;
}

}  // namespace vxl
