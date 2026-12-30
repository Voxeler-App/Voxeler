#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app.hpp"
#include "core/material.hpp"
#include "core/paths.hpp"

#ifdef __APPLE__
#define VOXELER_COMMAND "Cmd"
#else
#define VOXELER_COMMAND "Ctrl"
#endif

namespace vxl {
namespace {

constexpr ImVec4 kAccent{0.80f, 0.53f, 0.19f, 1.0f};

bool choice(const char* label, bool active, ImVec2 size = {0.0f, 0.0f}) {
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

struct AxisButton {
    const char* label;
    int axis;
};
constexpr std::array<AxisButton, 3> kAxes{{{"X", 0}, {"Y", 1}, {"Z", 2}}};

// One labeled row of X, Y, Z buttons. Returns the pressed axis or -1.
int axis_row(const char* label) {
    int pressed = -1;
    ImGui::PushID(label);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(80.0f);
    const float width = column_width(3);
    for (const AxisButton& b : kAxes) {
        if (b.axis > 0) ImGui::SameLine();
        if (ImGui::Button(b.label, {width, 0.0f})) pressed = b.axis;
    }
    ImGui::PopID();
    return pressed;
}

std::string layer_label(const Layer& l) {
    const auto it = l.attributes.find("_name");
    return it == l.attributes.end() || it->second.empty() ? "Layer " + std::to_string(l.id) : it->second;
}

}  // namespace

void App::menu_bar() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New", VOXELER_COMMAND "+N")) new_scene();
        if (ImGui::MenuItem("Open...", VOXELER_COMMAND "+O")) open_dialog();
        if (ImGui::MenuItem("Save", VOXELER_COMMAND "+S")) save();
        if (ImGui::MenuItem("Save as...", VOXELER_COMMAND "+Shift+S")) save_as();
        ImGui::Separator();
        if (ImGui::MenuItem("Export OBJ...")) export_obj();
        if (ImGui::MenuItem("Export PLY...")) export_ply();
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) confirm_discard([this] { finished_ = true; });
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Undo", VOXELER_COMMAND "+Z", false, editor_.can_undo())) editor_.undo();
        if (ImGui::MenuItem("Redo", VOXELER_COMMAND "+Shift+Z", false, editor_.can_redo())) editor_.redo();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Frame all", "Home")) frame_view();
        ImGui::MenuItem("Orthographic", "O", &camera().orthographic);
        ImGui::MenuItem("Walls", nullptr, &view_options_.show_walls);
        ImGui::MenuItem("Voxel edges", nullptr, &view_options_.show_edges);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    for (const auto& [label, mode] : {std::pair{"Sculpt", Mode::Sculpt}, std::pair{"Stage", Mode::Stage}, std::pair{"Render", Mode::Render}}) {
        if (choice(label, editor_.mode == mode)) {
            cancel_drag();
            editor_.mode = mode;
        }
    }
    ImGui::EndMainMenuBar();
}

void App::sculpt_tools() {
    BrushSettings& b = editor_.brush;
    ImGui::SeparatorText("Action");
    const float third = column_width(3);
    if (choice("Add", b.action == Action::Attach, {third, 0.0f})) b.action = Action::Attach;
    ImGui::SetItemTooltip("Add voxels (T)");
    ImGui::SameLine();
    if (choice("Erase", b.action == Action::Erase, {third, 0.0f})) b.action = Action::Erase;
    ImGui::SetItemTooltip("Remove voxels (R)");
    ImGui::SameLine();
    if (choice("Paint", b.action == Action::Paint, {third, 0.0f})) b.action = Action::Paint;
    ImGui::SetItemTooltip("Recolor voxels (G)");

    struct Entry {
        const char* label;
        const char* help;
        Tool tool;
    };
    const auto grid = [&](std::initializer_list<Entry> entries) {
        const float half = column_width(2);
        int column = 0;
        for (const Entry& e : entries) {
            if (column++ % 2) ImGui::SameLine();
            if (choice(e.label, b.tool == e.tool, {half, 0.0f})) b.tool = e.tool;
            ImGui::SetItemTooltip("%s", e.help);
        }
    };
    ImGui::SeparatorText("Brush");
    grid({{"Voxel", "Draw freely (V)", Tool::Pen}, {"Box", "Drag a rectangle (B)", Tool::Box}, {"Line", "Drag a line (L)", Tool::Line},
          {"Face", "Click or pull a flat side (F)", Tool::Face}, {"Region", "Connected voxels of one color (H)", Tool::Region}, {"Pick", "Take a color, or hold Alt (I)", Tool::PickColor}});
    if (b.tool == Tool::Pen || b.tool == Tool::Line) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##size", &b.size, 1, 32, "Size %d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::Checkbox("Round", &b.ball);
    }
    if (b.tool == Tool::Box) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##depth", &b.depth, 1, 64, "Layers %d", ImGuiSliderFlags_AlwaysClamp);
    }
    ImGui::SeparatorText("Select");
    grid({{"Area", "Drag on screen (S). Shift adds, Alt removes", Tool::SelectArea}, {"Connected", "Connected voxels of one color (W)", Tool::SelectRegion},
          {"By color", "Every voxel of one color (E)", Tool::SelectColor}, {"Move", "Drag the selection, or everything (M)", Tool::Move}});
    ImGui::BeginDisabled(!editor_.has_selection());
    const float half = column_width(2);
    if (ImGui::Button("Copy", {half, 0.0f})) editor_.copy();
    ImGui::SameLine();
    if (ImGui::Button("Delete", {half, 0.0f})) editor_.delete_selected();
    if (ImGui::Button("Recolor", {half, 0.0f})) editor_.recolor_selected();
    ImGui::SameLine();
    if (ImGui::Button("Deselect", {half, 0.0f})) editor_.clear_selection();
    ImGui::EndDisabled();

    ImGui::SeparatorText("Mirror");
    for (const AxisButton& a : kAxes) {
        if (a.axis > 0) ImGui::SameLine();
        ImGui::Checkbox(a.label, &b.mirror[static_cast<size_t>(a.axis)]);
    }
}

void App::sculpt_inspector() {
    color_inspector();
    if (editor_.active_node() < 0) {
        ImGui::SeparatorText("Model");
        ImGui::TextWrapped("The stage is empty. Add a model there first.");
        return;
    }
    ImGui::SeparatorText("Model");
    const VoxelModel& m = editor_.model();
    if (resize_for_ != editor_.revision()) {
        resize_ = {m.size().x, m.size().y, m.size().z};
        resize_for_ = editor_.revision();
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputInt3("##model size", resize_.data());
    const Vec3i size{resize_[0], resize_[1], resize_[2]};
    const float third = column_width(3);
    ImGui::BeginDisabled(size == m.size());
    if (ImGui::Button("Resize", {third, 0.0f})) editor_.edit_model(resized(m, size, {}));
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Fit", {third, 0.0f})) editor_.edit_model(fitted(m));
    ImGui::SetItemTooltip("Shrink the volume to its content");
    ImGui::SameLine();
    if (ImGui::Button("Double", {third, 0.0f})) editor_.edit_model(upscaled(m, 2));
    ImGui::SetItemTooltip("Twice the resolution");
    if (const int a = axis_row("Rotate"); a >= 0) editor_.turn_model(quarter_turn(a));
    if (const int a = axis_row("Flip"); a >= 0) editor_.turn_model(reflection(a));
    if (const int a = axis_row("Shift"); a >= 0) editor_.edit_model(shifted_wrapping(editor_.model(), unit_axis(a) * (ImGui::GetIO().KeyShift ? -1 : 1)));
    ImGui::SetItemTooltip("Hold Shift for the other way");
    const float half = column_width(2);
    if (ImGui::Button("Hollow", {half, 0.0f})) editor_.edit_model(hollowed(editor_.model()));
    ImGui::SameLine();
    if (ImGui::Button("Clear", {half, 0.0f})) editor_.edit_model(VoxelModel(editor_.model().size()));
}

void App::color_inspector() {
    const uint8_t index = editor_.brush.color;
    ImGui::SeparatorText(("Color " + std::to_string(index)).c_str());
    Document doc = editor_.document();
    const auto track = [&](bool changed) {
        if (changed) editor_.set_draft(doc);
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    };
    Rgba& c = doc.palette[index];
    ImVec4 rgb = to_imgui(c);
    ImGui::SetNextItemWidth(-1.0f);
    const bool picked = ImGui::ColorPicker3("##color", &rgb.x, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_DisplayHex);
    if (picked) {
        const auto channel = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
        c = {channel(rgb.x), channel(rgb.y), channel(rgb.z), c.a == 0 ? uint8_t{255} : c.a};
    }
    track(picked);

    Dict& stored = doc.materials[index];
    Material m = material_from(stored);
    int kind = static_cast<int>(m.kind);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::Combo("##material", &kind, "Matte\0Metal\0Glass\0Light\0")) {
        m.kind = static_cast<MaterialKind>(kind);
        stored = with_material(stored, m);
        editor_.apply(doc);
    }
    const auto slider = [&](const char* label, float& value, float low, float high) {
        ImGui::SetNextItemWidth(-90.0f);
        const bool changed = ImGui::SliderFloat(label, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (changed) stored = with_material(stored, m);
        track(changed);
    };
    if (m.kind == MaterialKind::Metal || m.kind == MaterialKind::Glass) slider("Roughness", m.roughness, 0.0f, 1.0f);
    if (m.kind == MaterialKind::Metal) slider("Metallic", m.metalness, 0.0f, 1.0f);
    if (m.kind == MaterialKind::Glass) {
        slider("Clarity", m.transparency, 0.0f, 1.0f);
        slider("Refraction", m.refraction, 1.0f, 3.0f);
        slider("Tint", m.density, 0.0f, 1.0f);
    }
    if (m.kind == MaterialKind::Emissive) {
        slider("Strength", m.emission, 0.0f, 1.0f);
        slider("Power", m.power, 0.0f, 4.0f);
    }
}

void App::palette_strip() {
    constexpr int kColumns = 32, kRows = 8;
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const float cell = std::floor(std::min(area.x / kColumns, area.y / kRows));
    if (cell < 4.0f) return;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("swatches", {cell * kColumns, cell * kRows});
    if (ImGui::IsItemActive() && ImGui::IsItemHovered()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const int column = std::min(static_cast<int>((mouse.x - origin.x) / cell), kColumns - 1), row = std::min(static_cast<int>((mouse.y - origin.y) / cell), kRows - 1);
        editor_.brush.color = static_cast<uint8_t>(std::min(row * kColumns + column + 1, 255));
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (int i = 1; i < 256; ++i) {
        const ImVec2 p{origin.x + static_cast<float>((i - 1) % kColumns) * cell, origin.y + static_cast<float>((i - 1) / kColumns) * cell};
        draw->AddRectFilled(p, {p.x + cell - 1.0f, p.y + cell - 1.0f}, ImGui::ColorConvertFloat4ToU32(to_imgui(editor_.document().palette[static_cast<size_t>(i)])), 2.0f);
        const Dict& material = editor_.document().materials[static_cast<size_t>(i)];
        if (const auto type = material.find("_type"); type != material.end() && type->second != "_diffuse") draw->AddCircleFilled({p.x + cell - 5.0f, p.y + 4.5f}, 2.2f, IM_COL32(255, 255, 255, 220));
        if (i == editor_.brush.color) {
            draw->AddRect({p.x - 1.0f, p.y - 1.0f}, {p.x + cell, p.y + cell}, IM_COL32(20, 20, 24, 255), 3.0f, 0, 4.0f);
            draw->AddRect({p.x - 1.0f, p.y - 1.0f}, {p.x + cell, p.y + cell}, IM_COL32(255, 214, 140, 255), 3.0f, 0, 2.0f);
        }
    }
}

void App::outline_node(int node) {
    const Document& doc = editor_.document();
    const TransformNode& t = transform_node(doc, node);
    const auto* group = std::get_if<GroupNode>(&doc.nodes.at(t.child));
    const std::string name = node_name(doc, node);
    const bool visible = !t.attributes.contains("_hidden") || t.attributes.at("_hidden") != "1";
    const auto& selected = editor_.selected_nodes();
    ImGui::PushID(node);
    bool shown = visible;
    if (ImGui::Checkbox("##visible", &shown)) editor_.apply(with_visibility(doc, node, shown));
    ImGui::SameLine();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (!group) flags |= ImGuiTreeNodeFlags_Leaf;
    if (std::find(selected.begin(), selected.end(), node) != selected.end()) flags |= ImGuiTreeNodeFlags_Selected;
    const bool open = ImGui::TreeNodeEx("node", flags, "%s", name.empty() ? ((group ? "Group " : "Model ") + std::to_string(node)).c_str() : name.c_str());
    const std::vector<int> children = group ? group->children : std::vector<int>{};
    if (ImGui::IsItemClicked()) editor_.select_node(node, ImGui::GetIO().KeyShift);
    if (open) {
        for (const int c : children) outline_node(c);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void App::stage_outline() {
    ImGui::SeparatorText("New model");
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputInt3("##new size", new_size_.data());
    if (ImGui::Button("Add", {-1.0f, 0.0f})) editor_.add_model({new_size_[0], new_size_[1], new_size_[2]});
    ImGui::SeparatorText("Scene");
    const Document doc = editor_.document();
    const auto& root = std::get<GroupNode>(doc.nodes.at(transform_node(doc, kRootNode).child));
    for (const int c : root.children)
        if (editor_.document().nodes.contains(c)) outline_node(c);
    ImGui::SeparatorText("Layers");
    for (const Layer& l : doc.layers) {
        ImGui::PushID(l.id);
        const auto hidden = l.attributes.find("_hidden");
        bool visible = hidden == l.attributes.end() || hidden->second != "1";
        if (ImGui::Checkbox(layer_label(l).c_str(), &visible)) editor_.apply(with_layer_visibility(doc, l.id, visible));
        ImGui::PopID();
    }
}

void App::stage_inspector() {
    const std::vector<int> selected = editor_.selected_nodes();
    if (selected.empty()) {
        ImGui::SeparatorText("Selection");
        ImGui::TextWrapped("Click a model to select it. Double-click to sculpt it.");
        return;
    }
    const int node = selected.front();
    const Document& doc = editor_.document();
    ImGui::SeparatorText(selected.size() == 1 ? "Selection" : (std::to_string(selected.size()) + " selected").c_str());
    std::array<char, 128> name{};
    std::snprintf(name.data(), name.size(), "%s", node_name(doc, node).c_str());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputTextWithHint("##name", "Name", name.data(), name.size(), ImGuiInputTextFlags_EnterReturnsTrue)) editor_.apply(with_name(doc, node, name.data()));

    Transform t = key_at(transform_node(editor_.document(), node), editor_.frame()).transform;
    std::array<int, 3> position{t.translation.x, t.translation.y, t.translation.z};
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::DragInt3("##position", position.data(), 0.2f)) editor_.draft_move_nodes(parent_transform(editor_.document(), node, editor_.frame()).rotation * (Vec3i{position[0], position[1], position[2]} - key_at(transform_node(editor_.document(), node), editor_.frame()).transform.translation));
    if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    if (const int a = axis_row("Rotate"); a >= 0) editor_.turn_nodes(quarter_turn(a));
    if (const int a = axis_row("Flip"); a >= 0) editor_.turn_nodes(reflection(a));

    const float half = column_width(2);
    if (ImGui::Button("Duplicate", {half, 0.0f})) editor_.duplicate_nodes(false);
    ImGui::SetItemTooltip("Independent copy (" VOXELER_COMMAND "+D)");
    ImGui::SameLine();
    if (ImGui::Button("Instance", {half, 0.0f})) editor_.duplicate_nodes(true);
    ImGui::SetItemTooltip("Copy that shares its voxels");
    if (ImGui::Button("Group", {half, 0.0f})) editor_.group_selected();
    ImGui::SameLine();
    if (ImGui::Button("Ungroup", {half, 0.0f})) editor_.ungroup_selected();
    if (ImGui::Button("Sculpt", {half, 0.0f})) {
        editor_.open_node(node);
        editor_.mode = Mode::Sculpt;
        frame_view();
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete", {half, 0.0f})) {
        editor_.delete_nodes();
        return;
    }

    if (editor_.selected_nodes().empty()) return;
    const int current = editor_.selected_nodes().front();
    const Document now = editor_.document();
    const int layer = transform_node(now, current).layer;
    std::string label = "None";
    for (const Layer& l : now.layers)
        if (l.id == layer) label = layer_label(l);
    ImGui::SetNextItemWidth(-60.0f);
    if (ImGui::BeginCombo("Layer", label.c_str())) {
        for (const Layer& l : now.layers)
            if (ImGui::Selectable((layer_label(l) + "##" + std::to_string(l.id)).c_str(), l.id == layer)) {
                Document next = now;
                for (const int n : editor_.selected_nodes()) next = with_layer(next, n, l.id);
                editor_.apply(std::move(next));
            }
        ImGui::EndCombo();
    }

    ImGui::SeparatorText("Animation");
    ImGui::TextWrapped("Keys at frame %d", editor_.frame());
    if (ImGui::Button("Key position", {half, 0.0f})) editor_.apply(with_transform_key(editor_.document(), current, editor_.frame()));
    ImGui::SameLine();
    if (ImGui::Button("Remove", {half, 0.0f})) editor_.apply(without_transform_key(editor_.document(), current, editor_.frame()));
    const bool leaf = leaf_nodes(editor_.document(), current) == std::vector<int>{current};
    ImGui::BeginDisabled(!leaf);
    if (ImGui::Button("Key voxels", {-1.0f, 0.0f})) editor_.apply(with_model_key(editor_.document(), current, editor_.frame()));
    ImGui::SetItemTooltip("Gives this frame its own copy of the voxels");
    ImGui::EndDisabled();
}

void App::timeline() {
    if (ImGui::Button(playing_ ? "Stop" : "Play", {64.0f, 0.0f})) {
        playing_ = !playing_;
        play_time_ = editor_.frame();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0f);
    ImGui::SliderFloat("##rate", &frames_per_second_, 1.0f, 60.0f, "%.0f fps", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    int frame = editor_.frame();
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderInt("##frame", &frame, 0, std::max(last_frame(editor_.document()) + 8, frame), "Frame %d", ImGuiSliderFlags_AlwaysClamp)) editor_.set_frame(frame);
}

void App::render_inspector() {
    Document doc = editor_.document();
    RenderSettings s = render_settings_from(doc.render_objects);
    const auto track = [&](bool changed) {
        if (changed) {
            doc.render_objects = with_render_settings(doc.render_objects, s);
            editor_.set_draft(doc);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    };
    const auto once = [&](bool changed) {
        if (!changed) return;
        doc.render_objects = with_render_settings(doc.render_objects, s);
        editor_.apply(doc);
    };
    const auto slider = [&](const char* label, float& value, float low, float high, ImGuiSliderFlags flags = 0) {
        ImGui::SetNextItemWidth(-90.0f);
        track(ImGui::SliderFloat(label, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp | flags));
    };
    const auto color = [&](const char* label, Vec3f& value) {
        ImGui::SetNextItemWidth(-90.0f);
        track(ImGui::ColorEdit3(label, &value.x, ImGuiColorEditFlags_DisplayHex));
    };
    ImGui::SeparatorText("Sun");
    slider("Brightness##sun", s.sun_intensity, 0.0f, 5.0f);
    slider("Height", s.sun_elevation, 0.0f, 90.0f);
    slider("Direction", s.sun_azimuth, 0.0f, 360.0f);
    slider("Softness", s.sun_size, 0.0f, 1.0f);
    color("Color##sun", s.sun_color);
    ImGui::SeparatorText("Sky");
    int sky = static_cast<int>(s.sky);
    ImGui::SetNextItemWidth(-90.0f);
    const bool changed_sky = ImGui::Combo("Type", &sky, "Plain\0Gradient\0HDR image\0");
    s.sky = static_cast<SkyKind>(sky);
    once(changed_sky);
    if (s.sky == SkyKind::Image) {
        if (ImGui::Button(renderer_.has_sky_image() ? "Replace image..." : "Choose image...", {-1.0f, 0.0f}))
            if (const auto path = host_.choose_open({"HDR image", "hdr"})) use_sky_image(*path);
        slider("Brightness##sky", s.image_intensity, 0.0f, 5.0f);
        slider("Turn", s.image_rotation, 0.0f, 1.0f);
    } else {
        slider("Brightness##sky", s.sky_intensity, 0.0f, 5.0f);
        color("Color##sky", s.sky_color);
    }
    once(ImGui::Checkbox("Ground", &s.ground));
    if (s.ground) color("Color##ground", s.ground_color);
    ImGui::SeparatorText("Camera");
    slider("View angle", s.field_of_view, 5.0f, 120.0f);
    slider("Blur", s.aperture, 0.0f, 8.0f);
    slider("Exposure", s.exposure, 0.05f, 10.0f, ImGuiSliderFlags_Logarithmic);
    once(ImGui::Checkbox("Filmic", &s.filmic));
    ImGui::SeparatorText("Quality");
    ImGui::SetNextItemWidth(-90.0f);
    track(ImGui::SliderInt("Bounces", &s.bounces, 1, 16, "%d", ImGuiSliderFlags_AlwaysClamp));
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::SliderInt("Samples", &max_samples_, 1, 8192, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    ImGui::Checkbox("Denoise", &denoise_);
    ImGui::SeparatorText("Image");
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::InputInt("Width", &image_width_, 0);
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::InputInt("Height##image", &image_height_, 0);
    image_width_ = std::clamp(image_width_, 1, 8192);
    image_height_ = std::clamp(image_height_, 1, 8192);
    if (exporting_) {
        if (ImGui::Button("Cancel", {-1.0f, 0.0f})) exporting_.reset();
    } else if (ImGui::Button("Save image...", {-1.0f, 0.0f})) {
        if (const auto path = host_.choose_save({"PNG image", "png"}, path_.empty() ? "render.png" : to_utf8(path_.stem()) + ".png")) {
            exporting_ = ImageExport{*path, image_width_, image_height_, max_samples_};
            renderer_.restart_render();
        }
    }
}

void App::dialogs() {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    if (!error_.empty()) ImGui::OpenPopup("Something went wrong");
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Something went wrong", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(420.0f);
        ImGui::TextUnformatted(error_.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Close", {120.0f, 0.0f}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            error_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (pending_ && error_.empty()) ImGui::OpenPopup("Unsaved changes");
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Save the current scene first?");
        const auto finish = [&](bool run) {
            const std::function<void()> action = std::move(pending_);
            pending_ = nullptr;
            ImGui::CloseCurrentPopup();
            if (run) action();
        };
        if (ImGui::Button("Save", {110.0f, 0.0f})) {
            if (save()) finish(true);
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't save", {110.0f, 0.0f})) finish(true);
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {110.0f, 0.0f}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) finish(false);
        ImGui::EndPopup();
    }
}

void App::shortcuts() {
    if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) cancel_drag();
    if (drag_ != Drag::None) return;
    const auto chord = [](ImGuiKeyChord c) { return ImGui::IsKeyChordPressed(c); };
    if (chord(ImGuiMod_Ctrl | ImGuiKey_Z)) editor_.undo();
    if (chord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z) || chord(ImGuiMod_Ctrl | ImGuiKey_Y)) editor_.redo();
    if (chord(ImGuiMod_Ctrl | ImGuiKey_S)) save();
    if (chord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S)) save_as();
    if (chord(ImGuiMod_Ctrl | ImGuiKey_N)) new_scene();
    if (chord(ImGuiMod_Ctrl | ImGuiKey_O)) open_dialog();
    if (ImGui::IsKeyPressed(ImGuiKey_Home)) frame_view();
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl || io.KeySuper) {
        if (editor_.mode == Mode::Sculpt) {
            if (chord(ImGuiMod_Ctrl | ImGuiKey_C)) editor_.copy();
            if (chord(ImGuiMod_Ctrl | ImGuiKey_X)) editor_.cut();
            if (chord(ImGuiMod_Ctrl | ImGuiKey_V)) editor_.paste();
            if (chord(ImGuiMod_Ctrl | ImGuiKey_A)) editor_.select_all();
            if (chord(ImGuiMod_Ctrl | ImGuiKey_D)) editor_.clear_selection();
        } else if (editor_.mode == Mode::Stage) {
            if (chord(ImGuiMod_Ctrl | ImGuiKey_D)) editor_.duplicate_nodes(false);
            if (chord(ImGuiMod_Ctrl | ImGuiKey_G)) editor_.group_selected();
        }
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_O, false)) camera().orthographic = !camera().orthographic;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false) && editor_.mode != Mode::Render) {
        editor_.mode = editor_.mode == Mode::Sculpt ? Mode::Stage : Mode::Sculpt;
    }
    if (editor_.mode == Mode::Sculpt) sculpt_shortcuts();
    if (editor_.mode == Mode::Stage) stage_shortcuts();
}

void App::sculpt_shortcuts() {
    BrushSettings& b = editor_.brush;
    for (const auto& [key, action] : {std::pair{ImGuiKey_T, Action::Attach}, std::pair{ImGuiKey_R, Action::Erase}, std::pair{ImGuiKey_G, Action::Paint}})
        if (ImGui::IsKeyPressed(key, false)) b.action = action;
    for (const auto& [key, tool] : {std::pair{ImGuiKey_V, Tool::Pen}, std::pair{ImGuiKey_B, Tool::Box}, std::pair{ImGuiKey_L, Tool::Line}, std::pair{ImGuiKey_F, Tool::Face},
                                    std::pair{ImGuiKey_H, Tool::Region}, std::pair{ImGuiKey_I, Tool::PickColor}, std::pair{ImGuiKey_S, Tool::SelectArea}, std::pair{ImGuiKey_W, Tool::SelectRegion},
                                    std::pair{ImGuiKey_E, Tool::SelectColor}, std::pair{ImGuiKey_M, Tool::Move}})
        if (ImGui::IsKeyPressed(key, false)) b.tool = tool;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) b.size = std::max(1, b.size - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) b.size = std::min(32, b.size + 1);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) editor_.delete_selected();
    if (editor_.active_node() < 0) return;
    const int step = ImGui::GetIO().KeyShift ? 8 : 1;
    for (const auto& [key, delta] : {std::pair{ImGuiKey_LeftArrow, Vec3i{-1, 0, 0}}, std::pair{ImGuiKey_RightArrow, Vec3i{1, 0, 0}}, std::pair{ImGuiKey_UpArrow, Vec3i{0, 1, 0}},
                                     std::pair{ImGuiKey_DownArrow, Vec3i{0, -1, 0}}, std::pair{ImGuiKey_PageUp, Vec3i{0, 0, 1}}, std::pair{ImGuiKey_PageDown, Vec3i{0, 0, -1}}})
        if (ImGui::IsKeyPressed(key)) editor_.nudge(delta * step);
}

void App::stage_shortcuts() {
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) editor_.delete_nodes();
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) editor_.turn_nodes(quarter_turn(2));
    const int step = ImGui::GetIO().KeyShift ? 8 : 1;
    for (const auto& [key, delta] : {std::pair{ImGuiKey_LeftArrow, Vec3i{-1, 0, 0}}, std::pair{ImGuiKey_RightArrow, Vec3i{1, 0, 0}}, std::pair{ImGuiKey_UpArrow, Vec3i{0, 1, 0}},
                                     std::pair{ImGuiKey_DownArrow, Vec3i{0, -1, 0}}, std::pair{ImGuiKey_PageUp, Vec3i{0, 0, 1}}, std::pair{ImGuiKey_PageDown, Vec3i{0, 0, -1}}})
        if (ImGui::IsKeyPressed(key)) editor_.move_nodes(delta * step);
}

}  // namespace vxl
