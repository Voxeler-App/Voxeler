#include "scene_facts.hpp"

#include <algorithm>
#include <array>

#include "core/edit_ops.hpp"
#include "core/tags.hpp"

namespace vxl::mcp {
namespace {

int64_t voxels_in(const VoxelModel& model) {
    int64_t out = 0;
    for (const PlacedBlock& b : blocks_of(model)) out += static_cast<int64_t>(b.cells->size()) - std::count(b.cells->begin(), b.cells->end(), uint8_t{0});
    return out;
}

void add_box(Json& facts, const std::string& before, const Box& box) {
    facts.set(before + "low", cell_facts(box.lo));
    facts.set(before + "size", cell_facts(box.size()));
}

// Those that are not alone. A long animation would fill the answer.
template <typename Key>
void add_keys(Json& facts, const std::string& name, const std::vector<Key>& keys) {
    constexpr size_t kTold = 64;
    if (keys.size() < 2) return;
    Json::List frames;
    for (const Key& k : std::span(keys).first(std::min(keys.size(), kTold))) frames.push_back(k.frame);
    facts.set(name, std::move(frames));
    if (keys.size() > kTold) facts.set(name + "_not_listed", keys.size() - kTold);
}

Json object_facts(const Document& doc, const Instance& i) {
    const VoxelModel& m = model_at(doc, i.model);
    Json out = Json::Members{{"kind", "object"}, {"visible", i.visible}, {"voxels", voxels_in(m)}};
    add_box(out, "", instance_bounds(doc, i));
    if (const auto content = content_bounds(m); content && *content != m.box()) add_box(out, "filled_", world_box(i, m.size(), *content));
    if (are_linked(doc, std::array{i.node})) out.set("linked", true);
    add_keys(out, "voxel_keys", std::get<ShapeNode>(doc.nodes.at(transform_node(doc, i.node).child)).keys);
    return out;
}

Json group_facts(const Document& doc, int node, int frame) {
    Json out = Json::Members{{"kind", "group"}, {"visible", !is_hidden(transform_node(doc, node).attributes)}};
    if (const auto bounds = node_bounds(doc, node, frame)) add_box(out, "", *bounds);
    return out;
}

}  // namespace

Json cell_facts(Vec3i c) { return Json::List{c.x, c.y, c.z}; }

std::vector<int> nodes_in_order(const Document& doc) {
    std::vector<int> out;
    const auto visit = [&](const auto& self, const GroupNode& group) -> void {
        for (const int node : group.children) {
            out.push_back(node);
            if (const auto* inner = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, node).child))) self(self, *inner);
        }
    };
    visit(visit, root_group(doc));
    return out;
}

Json node_facts(const Document& doc, int frame, std::span<const int> nodes) {
    std::map<int, Instance> instances;
    for (const Instance& i : flatten(doc, frame)) instances.emplace(i.node, i);
    const std::map<int, std::string> labels = node_labels(doc);
    const Parents parents = parents_of(doc);
    Json::List out;
    for (const int node : nodes) {
        const auto i = instances.find(node);
        Json facts = i == instances.end() ? group_facts(doc, node, frame) : object_facts(doc, i->second);
        facts.set("id", node);
        facts.set("name", labels.at(node));
        if (const int above = parents.at(node); above != kRootNode) facts.set("in_group", above);
        if (const std::vector<std::string> tags = tags_of(doc, node); !tags.empty()) facts.set("tags", Json::List(tags.begin(), tags.end()));
        add_keys(facts, "position_keys", transform_node(doc, node).keys);
        out.push_back(std::move(facts));
    }
    return out;
}

Json voxel_facts(const Document& doc, int frame, std::optional<int> object, const Box& box) {
    const Vec3i size = box.size();
    // The volume alone could overflow.
    if (std::max({size.x, size.y, size.z}) > kMaxCellsRead || volume(size) > kMaxCellsRead) throw InvalidArgument("the part has more than " + std::to_string(kMaxCellsRead) + " cells. Read it in smaller parts");
    std::vector<uint8_t> cells(static_cast<size_t>(volume(size)));
    for (const Instance& i : flatten(doc, frame)) {
        if (object ? i.node != *object : !i.visible) continue;
        const VoxelModel& m = model_at(doc, i.model);
        const Box part = overlap(box, instance_bounds(doc, i));
        if (is_empty(part)) continue;
        // Where two objects overlap, the later one is seen.
        for_each_cell(part.size(), [&](Vec3i q) {
            if (const uint8_t color = m.at(model_cell(i, m.size(), part.lo + q))) cells[offset_in(size, part.lo + q - box.lo)] = color;
        });
    }
    static const std::string kSigns = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    std::map<uint8_t, char> signs{{uint8_t{0}, '.'}};
    Json::Members legend;
    Json::List layers;
    for (int z = 0; z < size.z; ++z) {
        const auto layer = std::span(cells).subspan(offset_in(size, {0, 0, z}), static_cast<size_t>(size.x) * static_cast<size_t>(size.y));
        if (std::all_of(layer.begin(), layer.end(), [](uint8_t c) { return c == 0; })) continue;
        Json::List rows;
        for (int y = 0; y < size.y; ++y) {
            std::string row;
            for (const uint8_t color : layer.subspan(static_cast<size_t>(y) * static_cast<size_t>(size.x), static_cast<size_t>(size.x))) {
                if (!signs.contains(color)) {
                    if (legend.size() == kSigns.size()) throw InvalidArgument("the part has more than " + std::to_string(kSigns.size()) + " colors. Read it in smaller parts");
                    signs[color] = kSigns[legend.size()];
                    legend[std::string(1, signs[color])] = color;
                }
                row += signs[color];
            }
            rows.push_back(std::move(row));
        }
        layers.push_back(Json::Members{{"z", box.lo.z + z}, {"rows", std::move(rows)}});
    }
    Json out = Json::Members{{"colors", std::move(legend)}, {"layers", std::move(layers)}};
    add_box(out, "", box);
    return out;
}

}  // namespace vxl::mcp
