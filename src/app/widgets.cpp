#include "widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include <imgui_internal.h>

namespace vxl {
namespace {

constexpr ImVec4 kAccent{0.80f, 0.53f, 0.19f, 1.0f}, kBright{0.98f, 0.70f, 0.30f, 1.0f}, kInk{1.0f, 1.0f, 1.0f, 1.0f};

// The clickable background shared by icon buttons.
bool icon_surface(const char* label, bool active, ImVec2 size) {
    const bool pressed = ImGui::InvisibleButton(label, size);
    if (!ImGui::IsItemVisible()) return pressed;
    const ImGuiCol slot = ImGui::IsItemActive() ? ImGuiCol_ButtonActive : (ImGui::IsItemHovered() ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
    const ImU32 color = active ? ImGui::GetColorU32(kAccent) : ImGui::GetColorU32(slot);
    ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), color, ImGui::GetStyle().FrameRounding);
    return pressed;
}

ImVec4 faded(ImVec4 color) {
    color.w *= ImGui::GetStyle().Alpha;
    return color;
}

}  // namespace

bool tool_tile(Icon icon, const char* label, bool active, float width) {
    constexpr float kHeight = 47.0f, kIcon = 22.0f, kCaption = 10.5f;
    const bool pressed = icon_surface(label, active, {width, kHeight});
    const ImVec2 low = ImGui::GetItemRectMin();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw_icon(draw, icon, {low.x + width * 0.5f, low.y + 17.0f}, kIcon, faded(active ? kInk : ImGui::GetStyleColorVec4(ImGuiCol_Text)), faded(active ? kInk : kBright));
    ImGui::PushFont(nullptr, kCaption);
    const char* end = ImGui::FindRenderedTextEnd(label);
    const float text = ImGui::CalcTextSize(label, end).x;
    draw.AddText({std::round(low.x + (width - text) * 0.5f), low.y + kHeight - 15.0f}, ImGui::GetColorU32(active ? kInk : ImGui::GetStyleColorVec4(ImGuiCol_Text)), label, end);
    ImGui::PopFont();
    return pressed;
}

bool icon_choice(Icon icon, const char* label, bool active, float width) {
    constexpr float kIcon = 16.0f, kGap = 7.0f;
    const float height = ImGui::GetFrameHeight();
    const bool pressed = icon_surface(label, active, {width, height});
    const ImVec2 low = ImGui::GetItemRectMin();
    const char* end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 text = ImGui::CalcTextSize(label, end);
    const float left = std::round(low.x + (width - text.x - kIcon - kGap) * 0.5f);
    const ImVec4 ink = active ? kInk : ImGui::GetStyleColorVec4(ImGuiCol_Text);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw_icon(draw, icon, {left + kIcon * 0.5f, low.y + height * 0.5f}, kIcon, faded(ink), faded(active ? kInk : kBright));
    draw.AddText({left + kIcon + kGap, std::round(low.y + (height - text.y) * 0.5f)}, ImGui::GetColorU32(ink), label, end);
    return pressed;
}

bool icon_button(Icon icon, const char* label, float width) {
    const float height = ImGui::GetFrameHeight();
    const bool pressed = icon_surface(label, false, {width, height});
    const ImVec2 low = ImGui::GetItemRectMin();
    draw_icon(*ImGui::GetWindowDrawList(), icon, {low.x + width * 0.5f, low.y + height * 0.5f}, 16.0f, faded(ImGui::GetStyleColorVec4(ImGuiCol_Text)), faded(kBright));
    ImGui::SetItemTooltip("%.*s", static_cast<int>(ImGui::FindRenderedTextEnd(label) - label), label);
    return pressed;
}

bool tag_chip(const std::string& tag) {
    constexpr float kText = 12.0f, kSide = 7.0f, kInset = 3.0f;
    uint32_t hash = 2166136261u;
    for (const char c : tag) hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
    const float hue = static_cast<float>(hash % 360u) / 360.0f, height = ImGui::GetFrameHeight();
    const char* end = tag.data() + tag.size();
    ImGui::PushFont(nullptr, kText);
    const ImVec2 text = ImGui::CalcTextSize(tag.data(), end);
    ImGui::SetNextItemAllowOverlap();
    const bool pressed = ImGui::InvisibleButton(tag.c_str(), {std::ceil(text.x) + 2.0f * kSide, height});
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    ImVec4 fill{0.0f, 0.0f, 0.0f, 1.0f};
    ImGui::ColorConvertHSVtoRGB(hue, 0.50f, ImGui::IsItemHovered() ? 0.58f : 0.44f, fill.x, fill.y, fill.z);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled({low.x, low.y + kInset}, {high.x, high.y - kInset}, ImGui::GetColorU32(fill), height * 0.5f - kInset);
    draw.AddText({low.x + kSide, std::round(low.y + (height - text.y) * 0.5f)}, ImGui::GetColorU32(kInk), tag.data(), end);
    ImGui::PopFont();
    return pressed;
}

bool section(const char* label, bool open_at_first) {
    ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_Button));
    const bool open = ImGui::CollapsingHeader(label, open_at_first ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
    ImGui::PopStyleColor();
    return open;
}

void mark_in_use() {
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddCircleFilled({high.x - 14.0f, (low.y + high.y) * 0.5f}, 3.5f, ImGui::GetColorU32(kBright));
}

bool begin_groups(float group_width) {
    const float gap = ImGui::GetStyle().WindowPadding.x;
    const int columns = std::clamp(static_cast<int>((ImGui::GetContentRegionAvail().x + gap) / (group_width + gap)), 1, 6);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{gap * 0.5f, 0.0f});
    const bool open = ImGui::BeginTable("groups", columns, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    return open;
}

void next_group() { ImGui::TableNextColumn(); }

void end_groups() { ImGui::EndTable(); }

bool choice(const char* label, bool active, ImVec2 size) {
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccent);
    }
    const bool pressed = ImGui::Button(label, size);
    if (active) ImGui::PopStyleColor(2);
    return pressed;
}

float column_width(int columns) {
    return (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * static_cast<float>(columns - 1)) / static_cast<float>(columns);
}

ImVec4 to_imgui(Rgba c) { return {static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f, static_cast<float>(c.b) / 255.0f, 1.0f}; }

void explain(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
}

void row_icon(Icon icon, const char* name) {
    constexpr float kIcon = 17.0f, kWidth = 22.0f;
    const float height = ImGui::GetFrameHeight();
    ImGui::Dummy({kWidth, height});
    const ImVec2 low = ImGui::GetItemRectMin();
    draw_icon(*ImGui::GetWindowDrawList(), icon, {low.x + kWidth * 0.5f, low.y + height * 0.5f}, kIcon, faded(ImGui::GetStyleColorVec4(ImGuiCol_Text)), faded(kBright));
    ImGui::SetItemTooltip("%s", name);
    ImGui::SameLine();
}

void color_axes(float width) {
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x, field = (width - 2.0f * gap) / 3.0f;
    for (const AxisButton& b : kAxes) {
        const float left = low.x + std::round((field + gap) * static_cast<float>(b.axis));
        ImGui::GetWindowDrawList()->AddRectFilled({left, low.y + 5.0f}, {left + 2.5f, high.y - 5.0f}, b.color, 1.0f);
    }
}

int axis_row(Icon icon, const char* name, AxisAction action, const char* help) {
    constexpr float kIcon = 20.0f, kGap = 4.0f;
    int pressed = -1;
    row_icon(icon, name);
    const float width = column_width(3), height = ImGui::GetFrameHeight();
    for (const AxisButton& b : kAxes) {
        if (b.axis > 0) ImGui::SameLine();
        if (icon_surface((std::string(b.label) + "##" + name).c_str(), false, {width, height})) pressed = b.axis;
        const ImVec2 low = ImGui::GetItemRectMin(), text = ImGui::CalcTextSize(b.label);
        const float left = std::round(low.x + (width - kIcon - kGap - text.x) * 0.5f);
        ImDrawList& draw = *ImGui::GetWindowDrawList();
        draw_axis_icon(draw, action, b.axis, {left + kIcon * 0.5f, low.y + height * 0.5f}, kIcon, faded(ImGui::GetStyleColorVec4(ImGuiCol_Text)), faded(ImGui::ColorConvertU32ToFloat4(b.color)));
        draw.AddText({left + kIcon + kGap, std::round(low.y + (height - text.y) * 0.5f)}, ImGui::GetColorU32(ImGuiCol_Text), b.label);
        ImGui::SetItemTooltip("%s %s. %s", name, b.label, help);
    }
    return pressed;
}

}  // namespace vxl
