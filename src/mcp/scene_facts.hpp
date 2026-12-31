#pragma once

#include <optional>
#include <span>

#include "core/scene.hpp"
#include "json.hpp"

// What tools tell about a scene. Positions and sizes are in the scene.
namespace vxl::mcp {

Json cell_facts(Vec3i cell);

// Every object and group but the root, each group before what is in it.
std::vector<int> nodes_in_order(const Document& doc);
Json node_facts(const Document& doc, int frame, std::span<const int> nodes);

inline constexpr int kMaxCellsRead = 1 << 14;
// The cells of a box as text, one sign for each. Of one object, or of all that is visible without one.
Json voxel_facts(const Document& doc, int frame, std::optional<int> object, const Box& box);

}  // namespace vxl::mcp
