#include "properties_panel.hpp"

#include <algorithm>
#include <cstdio>
#include <tuple>

#include <imgui.h>

#include "core/edges.hpp"
#include "widgets.hpp"

namespace vxl {

void PropertiesPanel::draw() {
    if (editor_.active_node() < 0) {
        ImGui::TextWrapped("The scene is empty. Press + to make an object.");
        return;
    }
    const auto group = [&](const char* label, bool open_at_first, void (PropertiesPanel::*content)()) {
        next_group();
        // An action may have emptied the scene.
        if (section(label, open_at_first) && editor_.active_node() >= 0) (this->*content)();
    };
    if (!begin_groups(230.0f)) return;
    const bool several = editor_.selected_nodes().size() > 1;
    group(several ? "Objects##selected" : "Object", true, &PropertiesPanel::object_controls);
    if (parts_of(editor_.document(), editor_.selected_nodes()).size() > 1) group("Combine", true, &PropertiesPanel::combine_controls);
    if (several) group("Align", true, &PropertiesPanel::align_controls);
    else group("Voxels", true, &PropertiesPanel::voxel_controls);
    if (!several) group("Edges", true, &PropertiesPanel::edge_controls);
    end_groups();
}

void PropertiesPanel::object_controls() {
    const std::vector<int> selected = editor_.selected_nodes();
    const int node = selected.front();
    const bool several = selected.size() > 1;
    if (several) {
        ImGui::TextDisabled("%d selected", static_cast<int>(selected.size()));
    } else {
        std::array<char, 128> name{};
        std::snprintf(name.data(), name.size(), "%s", node_name(editor_.document(), node).c_str());
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##name", objects_.label_of(node).c_str(), name.data(), name.size());
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.apply(with_name(editor_.document(), node, name.data()));
    }

    if (are_linked(editor_.document(), selected)) {
        row_icon(Icon::Link, "Linked");
        if (ImGui::Button("Make independent", {-1.0f, 0.0f})) editor_.unlink_selected();
        explain("Shares its voxels with a copy, so that sculpting one changes both. This gives it its own");
    }

    row_icon(Icon::Move, "Position");
    constexpr float kGround = 30.0f;
    const Vec3i at = key_at(transform_node(editor_.document(), node), editor_.frame()).transform.translation;
    std::array<int, 3> position{at.x, at.y, at.z};
    const float beside = ImGui::GetContentRegionAvail().x - kGround - ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(beside);
    if (ImGui::DragInt3("##position", position.data(), 0.2f, -kMaxPosition, kMaxPosition, "%d", ImGuiSliderFlags_AlwaysClamp)) editor_.draft_move_nodes(parent_transform(editor_.document(), node, editor_.frame()).rotation * (Vec3i{position[0], position[1], position[2]} - key_at(transform_node(editor_.committed(), node), editor_.frame()).transform.translation));
    if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    color_axes(beside);
    ImGui::SetItemTooltip("Position along X, Y and Z. Drag, or double-click to type");
    ImGui::SameLine();
    if (icon_button(Icon::Ground, "To ground", kGround)) editor_.ground_selected();
    explain("To ground: drops or lifts it until it touches height 0");

    if (!several) object_size_controls();
    if (const int a = axis_row(Icon::Turn, "Rotate", AxisAction::Turn, "A quarter turn around this axis"); a >= 0) editor_.turn_nodes(quarter_turn(a));
    if (const int a = axis_row(Icon::Flip, "Flip", AxisAction::Flip, "Mirrors it along this axis"); a >= 0) editor_.turn_nodes(reflection(a));
}

void PropertiesPanel::object_size_controls() {
    const Vec3i now = editor_.size();
    if (resize_for_ != editor_.revision()) {
        resize_ = {now.x, now.y, now.z};
        resize_for_ = editor_.revision();
    }
    row_icon(Icon::Size, "Size");
    const float indent = ImGui::GetCursorPosX(), fields = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(fields);
    ImGui::InputInt3("##object size", resize_.data());
    color_axes(fields);
    ImGui::SetItemTooltip("Size along X, Y and Z. Type a new one, then press Resize or Scale");
    const Vec3i size{resize_[0], resize_[1], resize_[2]};
    ImGui::SetCursorPosX(indent);
    // The words are not equally long.
    const float part = column_width(4), wide = part * 1.16f, narrow = part * 0.84f;
    ImGui::BeginDisabled(size == now);
    if (ImGui::Button("Resize", {wide, 0.0f})) editor_.resize(size);
    explain("Gives the object the size typed above and leaves the voxels as they are");
    ImGui::SameLine();
    if (ImGui::Button("Scale", {wide, 0.0f})) editor_.stretch(size);
    explain("Stretches the voxels to the size typed above");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Fit", {narrow, 0.0f})) editor_.fit();
    explain("Shrinks the space to the voxels in it");
    ImGui::SameLine();
    if (ImGui::Button("x2", {narrow, 0.0f})) editor_.stretch(editor_.size() * 2);
    explain("Doubles the size. Each voxel becomes 2 x 2 x 2");
}

void PropertiesPanel::voxel_controls() {
    row_icon(Icon::Repeat, "Repeat");
    const float half = column_width(2);
    ImGui::SetNextItemWidth(half);
    ImGui::DragInt3("##repeat", repeat_.data(), 0.05f, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
    color_axes(half);
    ImGui::SetItemTooltip("How many side by side along X, Y and Z. 2 1 1 makes two along X");
    ImGui::SameLine();
    ImGui::BeginDisabled(repeat_ == std::array{1, 1, 1});
    if (ImGui::Button("Repeat", {half, 0.0f})) editor_.repeat({repeat_[0], repeat_[1], repeat_[2]});
    explain("Fills the object with copies of itself, side by side");
    ImGui::EndDisabled();
    if (const int a = axis_row(Icon::Shift, "Shift", AxisAction::Shift, "Slides the voxels by one. What leaves on one side comes back on the other. Hold Shift for the other way"); a >= 0) {
        editor_.clear_selection();
        editor_.nudge(unit_axis(a) * (ImGui::GetIO().KeyShift ? -1 : 1));
    }
    const float column = column_width(2);
    if (ImGui::Button("Hollow", {column, 0.0f})) editor_.edit_model(hollowed(editor_.model()));
    explain("Removes the voxels that are closed in on all sides, and leaves a shell");
    ImGui::SameLine();
    if (ImGui::Button("Clear", {column, 0.0f})) editor_.edit_model(VoxelModel(editor_.model().size()));
    explain("Removes all voxels");
}

void PropertiesPanel::edge_controls() {
    struct Entry {
        Icon icon;
        const char *label, *selection_help, *object_help;
        void (Editor::*apply)(int);
    };
    constexpr std::array<Entry, 3> kEntries{{
        {Icon::Dilate, "Dilate", "Selects the voxels around the selection too", "Adds voxels all around, in the color of the nearest one", &Editor::dilate},
        {Icon::Erode, "Erode", "Deselects the voxels next to those that are not selected", "Takes voxels away all around", &Editor::erode},
        {Icon::Feather, "Feather", "Thins out the edge of the selection at random. Then paint, delete or move it", "Thins out the surface at random", &Editor::feather},
    }};
    const bool selection = editor_.has_selection();
    ImGui::TextDisabled(selection ? "Of the selection" : "Of the whole object");
    ImGui::SetItemTooltip("With voxels selected, these change the selection. Otherwise they change the object");
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderInt("##reach", &reach_, 1, kMaxReach, "Distance %d", ImGuiSliderFlags_AlwaysClamp);
    const float width = column_width(3);
    for (size_t i = 0; i < kEntries.size(); ++i) {
        const Entry& e = kEntries[i];
        if (i > 0) ImGui::SameLine();
        if (tool_tile(e.icon, e.label, false, width)) (editor_.*e.apply)(reach_);
        explain(selection ? e.selection_help : e.object_help);
    }
}

void PropertiesPanel::combine_controls() {
    const std::string first = objects_.label_of(parts_of(editor_.document(), editor_.selected_nodes()).front());
    struct Entry {
        Boolean how;
        Icon icon;
        const char *label, *help;
    };
    constexpr std::array<Entry, 4> kEntries{{
        {Boolean::Union, Icon::Union, "Union", "Everything in one object"},
        {Boolean::Subtract, Icon::Subtract, "Subtract", "Cuts the others out of %s"},
        {Boolean::Intersect, Icon::Intersect, "Intersect", "Keeps what all of them share, in the colors of %s"},
        {Boolean::Exclude, Icon::Exclude, "Exclude", "Keeps what belongs to exactly one of them"},
    }};
    ImGui::TextDisabled("Base: %s", first.c_str());
    ImGui::SetItemTooltip("The object selected first. Subtract and Intersect start from it");
    const float width = column_width(4);
    for (const Entry& e : kEntries) {
        if (e.how != Boolean::Union) ImGui::SameLine();
        if (tool_tile(e.icon, e.label, false, width)) editor_.combine_selected(e.how);
        std::string help = e.help;
        if (const size_t at = help.find("%s"); at != std::string::npos) help.replace(at, 2, first);
        explain(e.how == Boolean::Union ? keys_.help(help.c_str(), Command::Union).c_str() : help.c_str());
    }
}

void PropertiesPanel::align_controls() {
    for (const AxisButton& b : kAxes) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(b.color), "%s", b.label);
        ImGui::SameLine();
        const float third = column_width(3);
        for (const auto& [label, edge, help] : {std::tuple{"Min", Edge::Low, "Lines up their lowest sides"}, std::tuple{"Center", Edge::Center, "Lines up their middles"}, std::tuple{"Max", Edge::High, "Lines up their highest sides"}}) {
            if (edge != Edge::Low) ImGui::SameLine();
            if (ImGui::Button((std::string(label) + "##align" + b.label).c_str(), {third, 0.0f})) editor_.align_selected(b.axis, edge);
            explain(help);
        }
    }
}

}  // namespace vxl
