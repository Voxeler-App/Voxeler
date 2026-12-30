#include <algorithm>
#include <cstdio>

#include "app.hpp"
#include "widgets.hpp"

namespace vxl {
namespace {

std::string layer_label(const Layer& l) {
    const auto it = l.attributes.find("_name");
    return it == l.attributes.end() || it->second.empty() ? "Layer " + std::to_string(l.id) : it->second;
}

struct Counters {
    int objects = 0, groups = 0;
};

void label_nodes(const Document& doc, int node, Counters& count, std::map<int, std::string>& out) {
    const auto* group = std::get_if<GroupNode>(&doc.nodes.at(transform_node(doc, node).child));
    const std::string name = node_name(doc, node), standard = group ? "Group " + std::to_string(++count.groups) : "Object " + std::to_string(++count.objects);
    out[node] = name.empty() ? standard : name;
    if (group)
        for (const int c : group->children) label_nodes(doc, c, count, out);
}

}  // namespace

const std::string& App::label_of(int node) {
    if (labels_revision_ != editor_.revision()) {
        labels_.clear();
        Counters count;
        for (const int c : root_group(editor_.document()).children) label_nodes(editor_.document(), c, count, labels_);
        labels_revision_ = editor_.revision();
    }
    return labels_[node];
}

void App::objects_panel() {
    ImGui::BeginDisabled(editor_.active_node() < 0);
    if (icon_choice(Icon::Move, "Move##object", arranging(), column_width(1))) toggle_moving();
    ImGui::SetItemTooltip("Drag objects around the scene (Q)");
    ImGui::EndDisabled();
    object_actions();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, {0.11f, 0.12f, 0.14f, 1.0f});
    if (ImGui::BeginChild("object list", {0.0f, -ImGui::GetFrameHeightWithSpacing()}, ImGuiChildFlags_AlwaysUseWindowPadding)) {
        const std::vector<int> top = root_group(editor_.document()).children;
        guarded_ui([&] {
            for (const int c : top)
                if (editor_.document().nodes.contains(c)) object_row(c);
        });
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::BeginDisabled(editor_.active_node() < 0);
    bool alone = editor_.alone();
    if (ImGui::Checkbox("Only this object", &alone)) editor_.set_alone(alone);
    ImGui::SetItemTooltip("Hide the others while you work (Tab)");
    ImGui::EndDisabled();
}

void App::properties_panel() {
    if (editor_.active_node() < 0) {
        ImGui::TextWrapped("The scene is empty. Press + to make an object.");
        animation_open_ = false;
        return;
    }
    const auto group = [&](const char* label, bool open_at_first, void (App::*content)()) {
        next_group();
        const bool open = section(label, open_at_first);
        // An action may have emptied the scene.
        if (open && editor_.active_node() >= 0) (this->*content)();
        return open;
    };
    if (!begin_groups(230.0f)) return;
    group("Object", true, &App::object_controls);
    group("Voxels", true, &App::voxel_controls);
    group("Arrange", false, &App::arrange_controls);
    group("Layers", false, &App::layer_controls);
    animation_open_ = group("Animation", false, &App::key_controls);
    end_groups();
}

void App::object_actions() {
    const float width = column_width(7);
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
    if (icon_button(Icon::Merge, "Merge into one", width)) editor_.merge_selected();
    ImGui::SameLine();
    if (icon_button(Icon::Trash, "Delete object", width)) editor_.delete_nodes();
    ImGui::EndDisabled();
}

// As large as the current one, and in the middle of the view.
void App::new_object() {
    editor_.add_model(editor_.active_node() >= 0 ? editor_.size() : Vec3i{32, 32, 32});
    take_brush();
    if (const auto b = editor_.selected_bounds()) camera_.target = to_float(b->lo + b->hi) * 0.5f;
}

void App::object_row(int node) {
    const Document& doc = editor_.document();
    const TransformNode& t = transform_node(doc, node);
    const auto* group = std::get_if<GroupNode>(&doc.nodes.at(t.child));
    const std::vector<int> children = group ? group->children : std::vector<int>{};
    const bool leaf = !group;
    const auto& selected = editor_.selected_nodes();
    ImGui::PushID(node);
    const bool shown = !is_hidden(t.attributes);
    if (icon_button(shown ? Icon::Eye : Icon::EyeOff, shown ? "Hide" : "Show", 26.0f)) editor_.apply(with_visibility(doc, node, !shown));
    ImGui::SameLine();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
    if (leaf) flags |= ImGuiTreeNodeFlags_Leaf;
    if (std::find(selected.begin(), selected.end(), node) != selected.end()) flags |= ImGuiTreeNodeFlags_Selected;
    const bool open = ImGui::TreeNodeEx("node", flags, "%s", label_of(node).c_str());
    if (ImGui::IsItemClicked()) {
        editor_.select_node(node, ImGui::GetIO().KeyShift);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) frame_object();
    }
    ImGui::SetItemTooltip("Shift+click selects several, double-click moves the view there");
    if (open) {
        for (const int c : children)
                if (editor_.document().nodes.contains(c)) object_row(c);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void App::object_controls() {
    const std::vector<int> selected = editor_.selected_nodes();
    const int node = selected.front();
    if (selected.size() > 1) {
        ImGui::TextDisabled("%d selected", static_cast<int>(selected.size()));
    } else {
        std::array<char, 128> name{};
        std::snprintf(name.data(), name.size(), "%s", node_name(editor_.document(), node).c_str());
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##name", label_of(node).c_str(), name.data(), name.size());
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.apply(with_name(editor_.document(), node, name.data()));
    }

    const Vec3i at = key_at(transform_node(editor_.document(), node), editor_.frame()).transform.translation;
    std::array<int, 3> position{at.x, at.y, at.z};
    ImGui::SetNextItemWidth(-62.0f);
    if (ImGui::DragInt3("Position", position.data(), 0.2f)) editor_.draft_move_nodes(parent_transform(editor_.document(), node, editor_.frame()).rotation * (Vec3i{position[0], position[1], position[2]} - key_at(transform_node(editor_.committed(), node), editor_.frame()).transform.translation));
    if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();

    const Vec3i now = editor_.size();
    if (resize_for_ != editor_.revision()) {
        resize_ = {now.x, now.y, now.z};
        resize_for_ = editor_.revision();
    }
    ImGui::SetNextItemWidth(-62.0f);
    ImGui::InputInt3("Size", resize_.data());
    const Vec3i size{resize_[0], resize_[1], resize_[2]};
    const float half = column_width(2);
    ImGui::BeginDisabled(size == now);
    if (ImGui::Button("Resize", {half, 0.0f})) editor_.resize(size);
    ImGui::SetItemTooltip("Change the space, keep the voxels");
    ImGui::SameLine();
    if (ImGui::Button("Scale", {half, 0.0f})) editor_.stretch(size);
    ImGui::SetItemTooltip("Stretch the voxels to the new size");
    ImGui::EndDisabled();
    if (const int a = axis_row("Rotate"); a >= 0) editor_.turn_nodes(quarter_turn(a));
    if (const int a = axis_row("Flip"); a >= 0) editor_.turn_nodes(reflection(a));
}

void App::voxel_controls() {
    const float third = column_width(3), half = column_width(2);
    if (ImGui::Button("Fit", {third, 0.0f})) editor_.fit();
    ImGui::SetItemTooltip("Shrink the space to the voxels in it");
    ImGui::SameLine();
    if (ImGui::Button("Double", {third, 0.0f})) editor_.stretch(editor_.size() * 2);
    ImGui::SetItemTooltip("Twice the resolution");
    ImGui::SameLine();
    if (ImGui::Button("Hollow", {third, 0.0f})) editor_.edit_model(hollowed(editor_.model()));
    ImGui::SetNextItemWidth(half);
    ImGui::DragInt3("##repeat", repeat_.data(), 0.05f, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Repeat", {half, 0.0f})) editor_.repeat({repeat_[0], repeat_[1], repeat_[2]});
    ImGui::SetItemTooltip("Copies side by side along X, Y and Z");
    if (const int a = axis_row("Shift"); a >= 0) {
        editor_.clear_selection();
        editor_.nudge(unit_axis(a) * (ImGui::GetIO().KeyShift ? -1 : 1));
    }
    ImGui::SetItemTooltip("Hold Shift for the other way");
    if (ImGui::Button("Clear", {-1.0f, 0.0f})) editor_.edit_model(VoxelModel(editor_.model().size()));
}

void App::arrange_controls() {
    for (const auto& [label, edge] : {std::pair{"Low", Edge::Low}, std::pair{"Center", Edge::Center}, std::pair{"High", Edge::High}})
        if (const int a = axis_row(label); a >= 0) editor_.align_selected(a, edge);
    if (ImGui::Button("To ground", {-1.0f, 0.0f})) editor_.ground_selected();
}

void App::layer_controls() {
    const Document& doc = editor_.document();
    const int current = transform_node(doc, editor_.selected_nodes().front()).layer;
    std::string label = "None";
    for (const Layer& l : doc.layers)
        if (l.id == current) label = layer_label(l);
    ImGui::SetNextItemWidth(-90.0f);
    if (ImGui::BeginCombo("This object", label.c_str())) {
        for (const Layer& l : doc.layers)
            if (ImGui::Selectable((layer_label(l) + "##" + std::to_string(l.id)).c_str(), l.id == current)) {
                Document next = doc;
                for (const int n : editor_.selected_nodes()) next = with_layer(next, n, l.id);
                editor_.apply(std::move(next));
            }
        ImGui::EndCombo();
    }
    const float half = column_width(2);
    for (size_t i = 0; i < doc.layers.size(); ++i) {
        const Layer& l = doc.layers[i];
        if (i % 2) ImGui::SameLine(half + ImGui::GetStyle().ItemSpacing.x);
        ImGui::PushID(l.id);
        const bool shown = !is_hidden(l.attributes);
        if (icon_button(shown ? Icon::Eye : Icon::EyeOff, shown ? "Hide layer" : "Show layer", 26.0f)) editor_.apply(with_layer_visibility(doc, l.id, !shown));
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(layer_label(l).c_str());
        ImGui::PopID();
    }
}

void App::key_controls() {
    const int node = editor_.selected_nodes().front();
    const float half = column_width(2);
    ImGui::TextDisabled("Keys at frame %d", editor_.frame());
    if (ImGui::Button("Key position", {half, 0.0f})) editor_.apply(with_transform_key(editor_.document(), node, editor_.frame()));
    ImGui::SameLine();
    const auto& keys = transform_node(editor_.document(), node).keys;
    const bool keyed = keys.size() > 1 && std::any_of(keys.begin(), keys.end(), [&](const TransformKey& k) { return k.frame == editor_.frame(); });
    ImGui::BeginDisabled(!keyed);
    if (ImGui::Button("Remove", {half, 0.0f})) editor_.apply(without_transform_key(editor_.document(), node, editor_.frame()));
    ImGui::EndDisabled();
    if (ImGui::Button("Key voxels", {-1.0f, 0.0f})) editor_.apply(with_model_key(editor_.document(), editor_.active_node(), editor_.frame()));
    ImGui::SetItemTooltip("Gives this frame its own copy of the voxels");
}

}  // namespace vxl
