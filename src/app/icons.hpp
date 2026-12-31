#pragma once

#include <imgui.h>

namespace vxl {

enum class Icon {
    Add, Erase, Paint, Script,
    Voxel, Box, Line, Face, Region, Stamp,
    Area, Linked, SameColor, Move, Pick,
    Copy, Recolor, Deselect, Trash,
    Plus, Link, Group, Ungroup, Union, Subtract, Intersect, Exclude,
    Eye, EyeOff, Play, Stop,
    Matte, Plastic, Metal, Glass, Wax, Light,
    Picture, Turntable, Film, Sprites, Save,
    Studio, Sunset, Night,
    Size, Turn, Flip, Shift, Repeat, Ground, KeyPosition, KeyVoxels,
    Dilate, Erode, Feather
};

// What a button does along one axis of the scene.
enum class AxisAction { Turn, Flip, Shift };

// Drawn from shapes, so they stay sharp at any size.
void draw_icon(ImDrawList& draw, Icon icon, ImVec2 center, float size, ImVec4 color, ImVec4 accent);
// The axis points the way it does in the view at first.
void draw_axis_icon(ImDrawList& draw, AxisAction action, int axis, ImVec2 center, float size, ImVec4 color, ImVec4 accent);

}  // namespace vxl
