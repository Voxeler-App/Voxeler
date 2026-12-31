#include "object_list.hpp"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

#include "core/tags.hpp"
#include "widgets.hpp"

namespace vxl {

const std::string& ObjectList::label_of(int node) {
    if (labels_revision_ != editor_.revision()) {
        labels_ = node_labels(editor_.document());
        labels_revision_ = editor_.revision();
    }
    return labels_[node];
}

bool ObjectList::draw() {
    view_wanted_ = false;
    const std::vector<int> top = root_group(editor_.document()).children;
    for (const int c : top)
        if (editor_.document().nodes.contains(c)) row(c);
    return view_wanted_;
}

void ObjectList::row(int node) {
    const Document& doc = editor_.document();
    const TransformNode& t = transform_node(doc, node);
    const auto* group = std::get_if<GroupNode>(&doc.nodes.at(t.child));
    const std::vector<int> children = group ? group->children : std::vector<int>{};
    const bool leaf = !group;
    const auto& selected = editor_.selected_nodes();
    const float top = ImGui::GetCursorScreenPos().y;
    ImGui::PushID(node);
    const bool shown = !is_hidden(t.attributes);
    if (icon_button(shown ? Icon::Eye : Icon::EyeOff, shown ? "Hide" : "Show", 26.0f)) editor_.apply(with_visibility(doc, node, !shown));
    ImGui::SameLine();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
    if (leaf) flags |= ImGuiTreeNodeFlags_Leaf;
    if (std::find(selected.begin(), selected.end(), node) != selected.end()) flags |= ImGuiTreeNodeFlags_Selected;
    // Tags lie on the row and take their own clicks.
    ImGui::SetNextItemAllowOverlap();
    const bool open = ImGui::TreeNodeEx("node", flags, "%s", label_of(node).c_str());
    if (ImGui::IsItemClicked()) {
        editor_.select_node(node, ImGui::GetIO().KeyShift);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) view_wanted_ = true;
    }
    ImGui::SetItemTooltip("Shift+click selects several, double-click moves the view there");
    tag_row(node);
    add_tag_menu(node, top);
    if (open) {
        for (const int c : children)
            if (editor_.document().nodes.contains(c)) row(c);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void ObjectList::tag_row(int node) {
    for (const std::string& tag : tags_of(editor_.document(), node)) {
        ImGui::SameLine();
        if (tag_chip(tag)) editor_.select_tagged(tag);
        ImGui::SetItemTooltip("Click selects all with this tag, right-click for more");
        tag_menu(node, tag);
    }
    // Room for the add button, so that scrolling to the end uncovers the last tag.
    ImGui::SameLine();
    ImGui::Dummy({ImGui::GetFrameHeight(), 0.0f});
}

std::vector<int> ObjectList::meant_with(int node) const {
    const std::vector<int>& selected = editor_.selected_nodes();
    return std::find(selected.begin(), selected.end(), node) == selected.end() ? std::vector<int>{node} : selected;
}

void ObjectList::tag_menu(int node, const std::string& tag) {
    if (!ImGui::BeginPopupContextItem()) return;
    if (ImGui::IsWindowAppearing()) std::snprintf(tag_name_.data(), tag_name_.size(), "%s", tag.c_str());
    ImGui::SetNextItemWidth(170.0f);
    if (ImGui::InputText("##rename tag", tag_name_.data(), tag_name_.size(), ImGuiInputTextFlags_EnterReturnsTrue)) {
        editor_.apply(with_renamed_tag(editor_.document(), tag, tag_name_.data()));
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemTooltip("Enter renames it on every object");
    const std::vector<int> tagged = tagged_nodes(editor_.document(), tag);
    const bool shown = editor_.any_shown(tagged);
    if (ImGui::MenuItem(shown ? "Hide all with this tag" : "Show all with this tag")) editor_.toggle_shown(tagged);
    const std::vector<int> meant = meant_with(node);
    if (ImGui::MenuItem(meant.size() > 1 ? "Remove from selected" : "Remove from this one")) editor_.apply(without_tag(editor_.document(), meant, tag));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// The button shows on the row under the pointer, at the edge of the list however far it is scrolled.
void ObjectList::add_tag_menu(int node, float top) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float left = ImGui::GetWindowPos().x, side = ImGui::GetFrameHeight();
    const float right = left + ImGui::GetWindowWidth() - style.WindowPadding.x - (ImGui::GetScrollMaxY() > 0.0f ? style.ScrollbarSize : 0.0f);
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect({left, top}, {right, top + side})) {
        ImGui::SameLine();
        ImGui::SetCursorScreenPos({right - side, top});
        if (icon_button(Icon::Plus, "Add tag", side)) {
            tag_name_.fill('\0');
            ImGui::OpenPopup("add tag");
        }
    }
    if (!ImGui::BeginPopup("add tag")) return;
    const std::vector<int> meant = meant_with(node);
    if (meant.size() > 1) ImGui::TextDisabled("%d selected", static_cast<int>(meant.size()));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(170.0f);
    if (ImGui::InputTextWithHint("##new tag", "New tag", tag_name_.data(), tag_name_.size(), ImGuiInputTextFlags_EnterReturnsTrue)) {
        editor_.apply(with_tag(editor_.document(), meant, tag_name_.data()));
        ImGui::CloseCurrentPopup();
    }
    for (const std::string& tag : all_tags(editor_.document())) {
        bool on = std::all_of(meant.begin(), meant.end(), [&](int n) {
            const std::vector<std::string> tags = tags_of(editor_.document(), n);
            return std::find(tags.begin(), tags.end(), tag) != tags.end();
        });
        if (ImGui::Checkbox((tag + "##add").c_str(), &on)) editor_.apply(on ? with_tag(editor_.document(), meant, tag) : without_tag(editor_.document(), meant, tag));
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

}  // namespace vxl
