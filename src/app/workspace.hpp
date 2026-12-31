#pragma once

#include <array>
#include <string>

#include <imgui.h>

#include "editor.hpp"

// Panels dock around the view and can be dragged anywhere. Each page keeps its own arrangement.
namespace vxl {

namespace panels {
inline constexpr const char *kTools = "Tools", *kColor = "Color", *kObjects = "Objects", *kProperties = "Properties", *kAnimation = "Animation", *kRender = "Render settings";
inline constexpr std::array kSculpt{kTools, kColor, kAnimation, kObjects, kProperties};
inline constexpr std::array kRenderPage{kRender};
}

struct FreeSpace {
    ImVec2 origin{}, size{};
};

// Submits the space below the menu bar and returns what the docked panels leave free.
FreeSpace dock_space(Mode page);
// A panel that a layout saved by an older version does not know opens as a tab beside another one. Call before drawing it.
void place_new_beside(const char* neighbor);
// Shows the one of two panels that share a place. False until both are docked.
bool bring_before(const char* panel, const char* other);
// Puts every panel back where a new installation has it.
void reset_docks();

// The arrangement as text. Dear ImGui crashes on some damaged layouts, so the text carries a checksum.
std::string saved_layout();
void restore_layout(const std::string& text);

}  // namespace vxl
