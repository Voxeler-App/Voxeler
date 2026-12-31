#pragma once

#include <imgui.h>

namespace vxl {

enum class Icon {
    Add, Erase, Paint, Script,
    Voxel, Box, Line, Face, Region, Stamp,
    Area, Linked, SameColor, Move, Pick,
    Copy, Recolor, Deselect, Trash,
    Plus, Link, Group, Ungroup, Merge,
    Eye, EyeOff, Play, Stop,
    Matte, Plastic, Metal, Glass, Wax, Light,
    Picture, Turntable, Film, Sprites, Save,
    Studio, Sunset, Night
};

// Drawn from shapes, so they stay sharp at any size.
void draw_icon(ImDrawList& draw, Icon icon, ImVec2 center, float size, ImVec4 color, ImVec4 accent);

}  // namespace vxl
