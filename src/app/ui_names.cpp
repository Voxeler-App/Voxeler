#include "ui_names.hpp"

#include <map>

#include <imgui_internal.h>

namespace {

struct Tracked {
    std::map<ImGuiID, vxl::WidgetBox> boxes;
    std::map<std::string, vxl::WidgetBox> named;
};
Tracked& tracked() {
    static Tracked t;
    return t;
}

}  // namespace

// Called by Dear ImGui when IMGUI_ENABLE_TEST_ENGINE is defined and tracking is on.
void ImGuiTestEngineHook_ItemAdd(ImGuiContext*, ImGuiID id, const ImRect& box, const ImGuiLastItemData*) { tracked().boxes[id] = {box.Min, box.Max}; }
void ImGuiTestEngineHook_ItemInfo(ImGuiContext*, ImGuiID id, const char* label, ImGuiItemStatusFlags) {
    // Whole windows report themselves too, and would hide the tab of the same name.
    if (ImGui::FindWindowByID(id)) return;
    const auto box = tracked().boxes.find(id);
    if (label && box != tracked().boxes.end()) tracked().named.emplace(label, box->second);
}
void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...) {}
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID) { return nullptr; }

namespace vxl {

void track_widgets(bool enabled) { ImGui::GetCurrentContext()->TestEngineHookItems = enabled; }

void forget_widgets() { tracked() = {}; }

std::optional<WidgetBox> find_widget(const std::string& label) {
    if (const auto it = tracked().named.find(label); it != tracked().named.end()) return it->second;
    // Some widgets, such as combo boxes, only report their id.
    for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        if (const auto it = tracked().boxes.find(ImHashStr(label.c_str(), 0, window->ID)); it != tracked().boxes.end()) return it->second;
    for (int i = 0; i < ImGui::GetCurrentContext()->Tables.GetMapSize(); ++i)
        if (const ImGuiTable* table = ImGui::GetCurrentContext()->Tables.TryGetMapData(i))
            if (const auto it = tracked().boxes.find(ImHashStr(label.c_str(), 0, table->ID)); it != tracked().boxes.end()) return it->second;
    return std::nullopt;
}

std::optional<WidgetBox> find_panel_tab(const std::string& panel) {
    const ImGuiWindow* window = ImGui::FindWindowByName(panel.c_str());
    if (!window || !window->DockIsActive) return std::nullopt;
    const ImRect& tab = window->DC.DockTabItemRect;
    return WidgetBox{tab.Min, tab.Max};
}

}  // namespace vxl
