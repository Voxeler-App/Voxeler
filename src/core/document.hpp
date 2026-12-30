#pragma once

#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "voxel_model.hpp"

namespace vxl {

using Dict = std::map<std::string, std::string>;
using ModelPtr = std::shared_ptr<const VoxelModel>;

struct Rgba {
    uint8_t r{}, g{}, b{}, a{};
    friend constexpr bool operator==(const Rgba&, const Rgba&) = default;
};
using Palette = std::array<Rgba, 256>;  // entry 0 is never displayed

struct Transform {
    Rotation rotation;
    Vec3i translation;
    friend bool operator==(const Transform&, const Transform&) = default;
};
Transform compose(const Transform& parent, const Transform& child);
Transform inverse(const Transform& t);

struct TransformKey {
    int frame = 0;
    Transform transform;
    Dict extra;
    friend bool operator==(const TransformKey&, const TransformKey&) = default;
};
struct TransformNode {
    Dict attributes;
    int child = -1;
    int layer = 0;
    std::vector<TransformKey> keys{TransformKey{}};
    friend bool operator==(const TransformNode&, const TransformNode&) = default;
};
struct GroupNode {
    Dict attributes;
    std::vector<int> children;
    friend bool operator==(const GroupNode&, const GroupNode&) = default;
};
struct ModelKey {
    int frame = 0;
    int model = 0;
    Dict extra;
    friend bool operator==(const ModelKey&, const ModelKey&) = default;
};
struct ShapeNode {
    Dict attributes;
    std::vector<ModelKey> keys;
    friend bool operator==(const ShapeNode&, const ShapeNode&) = default;
};
using SceneNode = std::variant<TransformNode, GroupNode, ShapeNode>;

struct Layer {
    int id = 0;
    Dict attributes;
    friend bool operator==(const Layer&, const Layer&) = default;
};

struct CameraSlot {
    int id = 0;
    Dict attributes;
    friend bool operator==(const CameraSlot&, const CameraSlot&) = default;
};

struct RawChunk {
    std::string id;
    std::vector<std::byte> content;
    std::vector<std::byte> children;
    friend bool operator==(const RawChunk&, const RawChunk&) = default;
};

inline constexpr int kRootNode = 0;

using Materials = std::array<Dict, 256>;  // by color

// Value type. Models and materials are shared and immutable, so copies are cheap and undo is a list of documents.
struct Document {
    int version = 150;
    std::vector<ModelPtr> models;
    Palette palette{};
    std::shared_ptr<const Materials> materials = std::make_shared<Materials>();
    std::map<int, SceneNode> nodes;
    std::vector<Layer> layers;
    std::vector<Dict> render_objects;
    std::vector<CameraSlot> cameras;
    std::vector<RawChunk> extra_chunks;
};

bool same_content(const Document& a, const Document& b);

Palette starter_palette();
Palette vox_fallback_palette();
Document new_document(Vec3i model_size);

}  // namespace vxl
