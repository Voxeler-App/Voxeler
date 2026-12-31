#include "workspace.hpp"

#include <algorithm>
#include <cstdint>

#include <imgui_internal.h>

#include "core/errors.hpp"

namespace vxl {
namespace {

constexpr ImGuiDockNodeFlags kDocks = static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_PassthruCentralNode) | ImGuiDockNodeFlags_NoDockingOverCentralNode;
constexpr ImGuiWindowFlags kHost = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings;

// FNV-1a. Catches accidents, not attacks.
std::string checksum(std::string_view text) {
    uint64_t hash = 14695981039346656037ull;
    for (const char c : text) hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return std::to_string(hash);
}

ImGuiID dock_id(Mode page) { return ImHashStr(page == Mode::Sculpt ? "sculpt docks" : "render docks"); }

// Takes a strip off one side and returns it.
ImGuiID cut(ImGuiID& rest, ImGuiDir side, float extent) {
    const ImVec2 size = ImGui::DockBuilderGetNode(rest)->Size;
    const float whole = side == ImGuiDir_Left || side == ImGuiDir_Right ? size.x : size.y;
    ImGuiID strip = 0;
    ImGui::DockBuilderSplitNode(rest, side, std::clamp(extent / std::max(whole, 1.0f), 0.05f, 0.9f), &strip, &rest);
    return strip;
}

void arrange_sculpt(ImGuiID rest) {
    const float bar = ImGui::GetFrameHeight();
    ImGui::DockBuilderDockWindow(panels::kTools, cut(rest, ImGuiDir_Left, 196.0f));
    ImGuiID right = cut(rest, ImGuiDir_Right, 272.0f);
    ImGui::DockBuilderDockWindow(panels::kObjects, cut(right, ImGuiDir_Up, 260.0f));
    ImGui::DockBuilderDockWindow(panels::kProperties, right);
    const ImGuiID bottom = cut(rest, ImGuiDir_Down, 200.0f + bar);
    ImGui::DockBuilderDockWindow(panels::kColor, bottom);
    ImGui::DockBuilderDockWindow(panels::kAnimation, bottom);
    ImGui::DockBuilderGetNode(bottom)->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr(panels::kColor));
}

void arrange_render(ImGuiID rest) { ImGui::DockBuilderDockWindow(panels::kRender, cut(rest, ImGuiDir_Right, 272.0f)); }

}  // namespace

FreeSpace dock_space(Mode page) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 origin{0.0f, ImGui::GetFrameHeight()}, size{display.x, std::max(display.y - origin.y, 1.0f)};
    ImGui::SetNextWindowPos(origin);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    ImGui::Begin("docks", nullptr, kHost);
    ImGui::PopStyleVar();
    for (const Mode m : {Mode::Sculpt, Mode::Render}) {
        const ImGuiID id = dock_id(m);
        if (!ImGui::DockBuilderGetNode(id)) {
            ImGui::DockBuilderAddNode(id, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(id, size);
            if (m == Mode::Sculpt) arrange_sculpt(id);
            else arrange_render(id);
            ImGui::DockBuilderFinish(id);
        }
        // The other page stays alive unseen, or its panels would come loose.
        ImGui::DockSpace(id, {0.0f, 0.0f}, m == page ? kDocks : kDocks | ImGuiDockNodeFlags_KeepAliveOnly);
    }
    ImGui::End();
    const ImGuiDockNode* center = ImGui::DockBuilderGetCentralNode(dock_id(page));
    return center ? FreeSpace{center->Pos, center->Size} : FreeSpace{};
}

void place_new_beside(const char* neighbor) {
    if (const ImGuiWindow* w = ImGui::FindWindowByName(neighbor); w && w->DockId) ImGui::SetNextWindowDockID(w->DockId, ImGuiCond_FirstUseEver);
}

bool bring_before(const char* panel, const char* other) {
    const ImGuiWindow *front = ImGui::FindWindowByName(panel), *back = ImGui::FindWindowByName(other);
    if (!front || !back || !front->DockNode || !back->DockNode) return false;
    if (front->DockNode != back->DockNode) return true;
    if (!front->DockNode->TabBar) return false;
    front->DockNode->TabBar->NextSelectedTabId = front->TabId;
    return true;
}

void reset_docks() {
    for (const Mode m : {Mode::Sculpt, Mode::Render}) ImGui::DockBuilderRemoveNode(dock_id(m));
}

std::string saved_layout() {
    const std::string body = ImGui::SaveIniSettingsToMemory();
    return checksum(body) + "\n" + body;
}

void restore_layout(const std::string& text) {
    const size_t line = text.find('\n');
    const std::string body = line == std::string::npos ? std::string() : text.substr(line + 1);
    if (line == std::string::npos || text.substr(0, line) != checksum(body)) throw FileError("The saved panel layout is damaged. The panels are back in their usual places.");
    ImGui::LoadIniSettingsFromMemory(body.data(), body.size());
}

}  // namespace vxl
