#pragma once

#include <array>
#include <string>

#include <imgui.h>

#include "format/document.hpp"
#include "icons.hpp"

// Small controls shared by the panels.
namespace vxl {

struct AxisButton {
    const char* label;
    int axis;
    ImU32 color;
};
inline constexpr std::array<AxisButton, 3> kAxes{{{"X", 0, IM_COL32(232, 92, 92, 255)}, {"Y", 1, IM_COL32(110, 205, 120, 255)}, {"Z", 2, IM_COL32(96, 150, 245, 255)}}};

// A button that stays lit while active.
bool choice(const char* label, bool active, ImVec2 size = {0.0f, 0.0f});
// An icon above a small caption.
bool tool_tile(Icon icon, const char* label, bool active, float width);
// An icon beside its label, lit while active.
bool icon_choice(Icon icon, const char* label, bool active, float width);
// An icon alone. The label names it and shows as its tooltip.
bool icon_button(Icon icon, const char* label, float width);
// A small label with rounded corners. The color follows from the name. Other widgets may lie on it.
bool tag_chip(const std::string& tag);
// A collapsible part of a panel.
bool section(const char* label, bool open_at_first);
// Shows on the section just drawn that what is in it has an effect.
void mark_in_use();
// Groups stack in a narrow panel and sit side by side in a wide one.
bool begin_groups(float group_width);
void next_group();
void end_groups();
float column_width(int columns);
ImVec4 to_imgui(Rgba c);
// Says what the last widget does, also while it is disabled.
void explain(const char* text);
// An icon in place of a label. What follows stands beside it.
void row_icon(Icon icon, const char* name);
// Marks the three number fields just drawn with the colors of the axes.
void color_axes(float width);
// One row of X, Y, Z buttons behind an icon. Returns the pressed axis or -1.
int axis_row(Icon icon, const char* name, AxisAction action, const char* help);

}  // namespace vxl
