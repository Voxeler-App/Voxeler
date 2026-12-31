#include "app.hpp"
#include "widgets.hpp"

namespace vxl {

void App::objects_panel() {
    ImGui::BeginDisabled(editor_.active_node() < 0);
    if (icon_choice(Icon::Move, "Move##object", arranging(), column_width(1))) toggle_moving();
    ImGui::SetItemTooltip("%s", keys_.help("Drag objects around the scene", Command::MoveObjects).c_str());
    ImGui::EndDisabled();
    object_actions();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, {0.11f, 0.12f, 0.14f, 1.0f});
    if (ImGui::BeginChild("object list", {0.0f, -ImGui::GetFrameHeightWithSpacing()}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar)) {
        guarded_ui([&] {
            if (objects_.draw()) frame_object();
        });
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::BeginDisabled(editor_.active_node() < 0);
    bool alone = editor_.alone();
    if (ImGui::Checkbox("Only this object", &alone)) editor_.set_alone(alone);
    ImGui::SetItemTooltip("%s", keys_.help("Hide the others while you work", Command::OnlyThis).c_str());
    ImGui::EndDisabled();
}

void App::properties_panel() { properties_.draw(); }

void App::object_actions() {
    const float width = column_width(6);
    if (icon_button(Icon::Plus, "New object", width)) new_object();
    ImGui::BeginDisabled(editor_.active_node() < 0);
    ImGui::SameLine();
    if (icon_button(Icon::Copy, "Duplicate", width)) editor_.duplicate_nodes(false);
    ImGui::SameLine();
    if (icon_button(Icon::Link, "Linked copy", width)) editor_.duplicate_nodes(true);
    ImGui::SameLine();
    if (icon_button(Icon::Group, "Group", width)) editor_.group_selected();
    ImGui::SameLine();
    if (icon_button(Icon::Ungroup, "Ungroup", width)) editor_.ungroup_selected();
    ImGui::SameLine();
    if (icon_button(Icon::Trash, "Delete object", width)) editor_.delete_nodes();
    ImGui::EndDisabled();
}

// As large as the current one, and in the middle of the view.
void App::new_object() {
    editor_.add_model(editor_.active_node() >= 0 ? editor_.size() : Vec3i{32, 32, 32});
    take_brush();
    if (const auto b = editor_.selected_bounds()) view_.camera.target = to_float(b->lo + b->hi) * 0.5f;
}

}  // namespace vxl
