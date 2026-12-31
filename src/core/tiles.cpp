#include "tiles.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <tuple>

#include "scene.hpp"

namespace vxl {
namespace {

constexpr const char* kSizes = "_vxl_sizes";  // one per model key, as "x y z", separated by commas
// Of all objects made from tiles together, empty space included. A damaged file must not ask for more.
constexpr int64_t kMaxJoinedSpace = int64_t{1} << 40;

using Place = std::tuple<int, int, int>;
Place place_of(Vec3i v) { return {v.z, v.y, v.x}; }

std::string text_of(const std::vector<Vec3i>& sizes) {
    std::string out;
    for (const Vec3i s : sizes) out += (out.empty() ? "" : ",") + std::to_string(s.x) + " " + std::to_string(s.y) + " " + std::to_string(s.z);
    return out;
}

std::optional<std::vector<Vec3i>> sizes_in(const std::string& text) {
    std::vector<Vec3i> out;
    std::istringstream in(text);
    for (std::string part; std::getline(in, part, ',');) {
        std::istringstream numbers(part);
        Vec3i s;
        std::string rest;
        if (!(numbers >> s.x >> s.y >> s.z) || numbers >> rest) return std::nullopt;
        if (std::min({s.x, s.y, s.z}) < 1 || std::max({s.x, s.y, s.z}) > kMaxModelSize || volume(s) > kMaxModelSpace) return std::nullopt;
        out.push_back(s);
    }
    return out;
}

// Keeps the models in use, by where each belongs.
Document with_models_in_order(Document doc, const std::vector<std::pair<int, int>>& order) {
    std::vector<bool> used(doc.models.size());
    for (const auto& [id, node] : doc.nodes)
        if (const auto* s = std::get_if<ShapeNode>(&node))
            for (const ModelKey& k : s->keys) used[static_cast<size_t>(k.model)] = true;
    std::vector<size_t> kept;
    for (size_t i = 0; i < used.size(); ++i)
        if (used[i]) kept.push_back(i);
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

std::vector<std::pair<int, int>> as_they_are(const Document& doc) {
    std::vector<std::pair<int, int>> order;
    for (size_t i = 0; i < doc.models.size(); ++i) order.push_back({static_cast<int>(i), -1});
    return order;
}

// The corner has to be on the edge of a block.
VoxelModel cut_out(const VoxelModel& model, const Box& box) {
    VoxelModel out(box.size());
    const Vec3i low = block_of(box.lo);
    for_each_cell(out.blocks(), [&](Vec3i b) {
        if (model.block(b + low)) out.share_block(b, model, b + low);
    });
    return out;
}

std::set<Place> filled_tiles(const VoxelModel& model) {
    std::set<Place> out;
    for (const PlacedBlock& b : blocks_of(model))
        if (std::any_of(b.cells->begin(), b.cells->end(), [](uint8_t c) { return c != 0; })) out.insert(place_of(b.at * kBlockSize / kMaxTileSize));
    return out;
}

struct Tile {
    const TransformNode* place;
    const ShapeNode* shape;
};

std::optional<std::vector<Tile>> tiles_of(const Document& doc, const GroupNode& group, size_t keys) {
    std::vector<Tile> out;
    for (const int c : group.children) {
        const TransformNode& place = transform_node(doc, c);
        const auto* shape = std::get_if<ShapeNode>(&doc.nodes.at(place.child));
        if (!shape || is_hidden(place.attributes) || shape->keys.size() != keys) return std::nullopt;
        out.push_back({&place, shape});
        for (size_t k = 0; k < keys; ++k)
            if (shape->keys[k].frame != out.front().shape->keys[k].frame) return std::nullopt;
        // One that moves between those frames cannot be part of an object.
        for (size_t k = 1; k < place.keys.size(); ++k)
            if (std::none_of(shape->keys.begin(), shape->keys.end(), [&](const ModelKey& key) { return key.frame == place.keys[k].frame; })) return std::nullopt;
    }
    return out.empty() ? std::nullopt : std::optional(std::move(out));
}

// Where the lowest cell of a tile is in the whole model. Nothing when that is not on the grid.
std::optional<Vec3i> corner_of(const Tile& tile, int frame, Vec3i tile_size, Vec3i whole) {
    const Transform& t = key_at(*tile.place, frame).transform;
    const Vec3i low = t.translation - tile_size / 2 + whole / 2, end = low + tile_size;
    for (int a = 0; a < 3; ++a)
        if (low[a] < 0 || low[a] % kMaxTileSize != 0 || end[a] > whole[a]) return std::nullopt;
    return t.rotation == Rotation{} ? std::optional(low) : std::nullopt;
}

}  // namespace

Document with_tiles(const Document& doc) {
    const auto is_large = [&](const ModelKey& k) {
        const Vec3i size = doc.models[static_cast<size_t>(k.model)]->size();
        return std::max({size.x, size.y, size.z}) > kMaxTileSize;
    };
    Document out = doc;
    std::vector<std::pair<int, int>> order = as_they_are(doc);
    std::map<std::pair<int, Place>, int> made;
    const auto tile_of = [&](int model, Vec3i tile) {
        const auto [it, added] = made.try_emplace({model, place_of(tile)}, static_cast<int>(out.models.size()));
        if (added) {
            const VoxelModel& whole = *doc.models[static_cast<size_t>(model)];
            const Box box = overlap({tile * kMaxTileSize, (tile + Vec3i{1, 1, 1}) * kMaxTileSize}, whole.box());
            const bool beyond = std::min({box.size().x, box.size().y, box.size().z}) <= 0;
            out.models.push_back(std::make_shared<VoxelModel>(beyond ? VoxelModel({1, 1, 1}) : cut_out(whole, box)));
            order.push_back({model, static_cast<int>(made.size())});
        }
        return it->second;
    };
    bool any = false;
    std::set<int> cut;
    int64_t space = 0;
    int next = next_node_id(doc);
    for (const auto& [id, node] : doc.nodes) {
        const auto* shape = std::get_if<ShapeNode>(&node);
        if (!shape || std::none_of(shape->keys.begin(), shape->keys.end(), is_large)) continue;
        any = true;
        std::vector<Vec3i> sizes;
        std::set<Place> tiles{Place{}};
        for (const ModelKey& k : shape->keys) {
            const VoxelModel& whole = *doc.models[static_cast<size_t>(k.model)];
            sizes.push_back(whole.size());
            tiles.merge(filled_tiles(whole));
            if (cut.insert(k.model).second) space += volume(whole.size());
            if (space > kMaxJoinedSpace) throw VoxFormatError("the scene is too large for a .vox file");
        }
        GroupNode group{shape->attributes, {}};
        group.attributes[kSizes] = text_of(sizes);
        for (const auto& [z, y, x] : tiles) {
            TransformNode place;
            place.child = next + 1;
            place.keys.clear();
            ShapeNode part;
            for (size_t k = 0; k < sizes.size(); ++k) {
                const int model = tile_of(shape->keys[k].model, {x, y, z});
                const Vec3i size = out.models[static_cast<size_t>(model)]->size();
                TransformKey key;
                key.frame = shape->keys[k].frame;
                key.transform.translation = Vec3i{x, y, z} * kMaxTileSize + size / 2 - sizes[k] / 2;
                if (place.keys.empty() || place.keys.back().transform != key.transform) place.keys.push_back(key);
                part.keys.push_back({shape->keys[k].frame, model, shape->keys[k].extra});
            }
            out.nodes[next] = std::move(place);
            out.nodes[next + 1] = std::move(part);
            group.children.push_back(next);
            next += 2;
        }
        out.nodes[id] = std::move(group);
    }
    return any ? with_models_in_order(std::move(out), order) : doc;
}

Document without_tiles(const Document& doc) {
    Document out = doc;
    std::vector<std::pair<int, int>> order = as_they_are(doc);
    std::map<std::pair<std::string, std::vector<int>>, int> made;  // by size and tiles, so that linked copies stay linked
    int64_t space = 0;
    bool any = false;
    for (const auto& [id, node] : doc.nodes) {
        const auto* group = std::get_if<GroupNode>(&node);
        const auto found = group ? group->attributes.find(kSizes) : Dict::const_iterator{};
        if (!group || found == group->attributes.end()) continue;
        const auto sizes = sizes_in(found->second);
        const auto tiles = sizes ? tiles_of(doc, *group, sizes->size()) : std::nullopt;
        if (!tiles) continue;

        ShapeNode shape{group->attributes, {}};
        shape.attributes.erase(kSizes);
        for (size_t k = 0; k < sizes->size(); ++k) {
            const Vec3i whole = (*sizes)[k];
            const ModelKey& first = tiles->front().shape->keys[k];
            std::vector<std::pair<int, Vec3i>> corners;
            bool fits = true;
            for (const Tile& t : *tiles) {
                const int model = t.shape->keys[k].model;
                const VoxelModel& part = *doc.models[static_cast<size_t>(model)];
                // It may only be there for another frame.
                if (blocks_of(part).empty()) continue;
                const auto low = corner_of(t, first.frame, part.size(), whole);
                if (low) corners.push_back({model, *low});
                fits = fits && low;
            }
            if (!fits) break;
            std::vector<int> parts{first.model};
            for (const auto& [model, low] : corners) parts.insert(parts.end(), {model, low.x, low.y, low.z});
            const auto [it, added] = made.try_emplace({text_of({whole}), std::move(parts)}, static_cast<int>(out.models.size()));
            if (added) {
                space += volume(whole);
                if (space > kMaxJoinedSpace) throw VoxFormatError("the objects exceed the total size limit");
                VoxelModel model(whole);
                for (const auto& [part, low] : corners) {
                    const VoxelModel& tile = *doc.models[static_cast<size_t>(part)];
                    for (const PlacedBlock& b : blocks_of(tile)) model.share_block(b.at + block_of(low), tile, b.at);
                }
                out.models.push_back(std::make_shared<VoxelModel>(std::move(model)));
                order.push_back({corners.empty() ? first.model : corners.front().first, 0});
            }
            shape.keys.push_back({first.frame, it->second, first.extra});
        }
        if (shape.keys.size() != sizes->size()) continue;
        any = true;
        for (const int c : group->children) {
            out.nodes.erase(transform_node(doc, c).child);
            out.nodes.erase(c);
        }
        out.nodes[id] = std::move(shape);
    }
    return any ? with_models_in_order(std::move(out), order) : doc;
}

}  // namespace vxl
