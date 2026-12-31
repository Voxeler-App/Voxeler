#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <utility>

#include <imgui_internal.h>

#include "app.hpp"
#include "core/paths.hpp"
#include "core/voxelize.hpp"
#include "render/image_io.hpp"
#include "widgets.hpp"
#include "workspace.hpp"

namespace vxl {
namespace {

struct ToolEntry {
    Icon icon;
    const char* label;
    const char* help;
    Tool tool;
    Command command;
};
constexpr std::array kBrushes{ToolEntry{Icon::Voxel, "Voxel", "Draw freely", Tool::Pen, Command::Voxel},
                              ToolEntry{Icon::Box, "Box", "Drag from corner to corner. Pull it onto a wall or other voxels to raise it", Tool::Box, Command::Box},
                              ToolEntry{Icon::Line, "Line", "Drag a line", Tool::Line, Command::Line},
                              ToolEntry{Icon::Face, "Face", "Click or pull a flat side", Tool::Face, Command::Face},
                              ToolEntry{Icon::Region, "Region", "Connected voxels of one color", Tool::Region, Command::Region},
                              ToolEntry{Icon::Stamp, "Stamp", "Place a drawing or a model", Tool::Stamp, Command::Stamp}};
constexpr std::array kSelectors{ToolEntry{Icon::Area, "Area", "Drag on screen. Shift adds, Alt removes", Tool::SelectArea, Command::Area},
                                ToolEntry{Icon::Linked, "Linked", "Connected voxels of one color", Tool::SelectRegion, Command::Linked},
                                ToolEntry{Icon::SameColor, "Color", "Every voxel of one color", Tool::SelectColor, Command::SameColor},
                                ToolEntry{Icon::Move, "Move", "Drag the selected voxels inside the object", Tool::Move, Command::Move},
                                ToolEntry{Icon::Pick, "Pick", "Take a color, or hold Alt", Tool::PickColor, Command::Pick}};
struct ActionEntry {
    Icon icon;
    const char* label;
    const char* help;
    Action action;
    Command command;
};
constexpr std::array kActions{ActionEntry{Icon::Add, "Add", "Add voxels", Action::Attach, Command::Add},
                              ActionEntry{Icon::Erase, "Erase", "Remove voxels", Action::Erase, Command::Erase},
                              ActionEntry{Icon::Paint, "Paint", "Recolor voxels", Action::Paint, Command::Paint},
                              ActionEntry{Icon::Script, "Script", "Let a formula fill the shape", Action::Script, Command::Script}};

}  // namespace

void App::menu_bar() {
    if (!ImGui::BeginMainMenuBar()) return;
    // Dear ImGui wants texts that last until the menu is drawn.
    std::array<std::string, static_cast<size_t>(Command::Count)> texts;
    const auto keys = [&](Command c) { return (texts[static_cast<size_t>(c)] = keys_.text(c)).c_str(); };
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New", keys(Command::New))) new_scene();
        if (ImGui::MenuItem("Open...", keys(Command::Open))) open_dialog();
        if (ImGui::BeginMenu("Open recent", !recent_.empty())) {
            for (const std::filesystem::path& path : std::vector(recent_)) {
                ImGui::PushID(to_utf8(path).c_str());
                if (ImGui::MenuItem(to_utf8(path.filename()).c_str())) open_recent(path);
                ImGui::SetItemTooltip("%s", to_utf8(path).c_str());
                ImGui::PopID();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Clear list")) {
                recent_.clear();
                keep_recent_files();
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Save", keys(Command::Save))) save();
        if (ImGui::MenuItem("Save as...", keys(Command::SaveAs))) save_as();
        ImGui::Separator();
        if (ImGui::BeginMenu("Add")) {
            for (const auto& [label, type] : {std::pair{"Qubicle...", platform::FileType{"Qubicle model", "qb"}}, std::pair{"Points XYZ...", platform::FileType{"Point cloud", "xyz"}},
                                              std::pair{"Points PLY...", platform::FileType{"Point cloud", "ply"}}, std::pair{"Mesh OBJ...", platform::FileType{"Wavefront model", "obj"}},
                                              std::pair{"Picture...", platform::FileType{"PNG image", "png"}}})
                if (ImGui::MenuItem(label)) load_dialog(type);
            if (ImGui::MenuItem("Voxel scene...")) add_vox_dialog();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Export")) {
            if (ImGui::MenuItem("For games...")) games_.open(editor_.document(), editor_.frame());
            ImGui::Separator();
            if (ImGui::MenuItem("OBJ...")) export_voxel_obj();
            if (ImGui::MenuItem("Smooth OBJ...")) export_smooth_obj();
            ImGui::SetItemTooltip("Rounds off the steps between voxels");
            if (ImGui::MenuItem("PLY...")) export_ply();
            if (ImGui::MenuItem("glTF...")) export_gltf();
            if (ImGui::MenuItem("Slice image...")) export_slices();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Palette")) {
            for (const auto& [label, type] : {std::pair{"Open PNG...", platform::FileType{"Palette image", "png"}}, std::pair{"Open GPL...", platform::FileType{"GIMP palette", "gpl"}},
                                              std::pair{"Open PAL...", platform::FileType{"JASC palette", "pal"}},
                                              std::pair{"Open HEX...", platform::FileType{"Hex palette", "hex"}}})
                if (ImGui::MenuItem(label)) open_palette(type);
            ImGui::Separator();
            if (ImGui::MenuItem("Save PNG...")) save_palette_image();
            if (ImGui::MenuItem("Save GPL...")) save_palette_text();
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) confirm_discard([this] { quit(); });
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Undo", keys(Command::Undo), false, editor_.can_undo())) editor_.undo();
        if (ImGui::MenuItem("Redo", keys(Command::Redo), false, editor_.can_redo())) editor_.redo();
        ImGui::Separator();
        const bool sculpting = editor_.mode == Mode::Sculpt && !arranging() && editor_.active_node() >= 0, selected = sculpting && editor_.has_selection();
        if (ImGui::MenuItem("Cut", keys(Command::Cut), false, selected)) editor_.cut();
        if (ImGui::MenuItem("Copy##edit", keys(Command::Copy), false, selected)) editor_.copy();
        if (ImGui::MenuItem("Paste", keys(Command::Paste), false, sculpting && editor_.can_paste())) editor_.paste();
        ImGui::Separator();
        if (ImGui::MenuItem("Select all", keys(Command::SelectAll), false, sculpting)) editor_.select_all();
        if (ImGui::MenuItem("Deselect##edit", keys(Command::Deselect), false, selected)) editor_.clear_selection();
        if (ImGui::MenuItem("Invert selection", keys(Command::Invert), false, editor_.mode == Mode::Sculpt && editor_.active_node() >= 0)) invert_selection();
        ImGui::Separator();
        if (ImGui::MenuItem("Shortcuts...")) choosing_keys_ = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Frame all", keys(Command::FrameAll))) frame_view();
        if (ImGui::MenuItem("Frame object", keys(Command::FrameObject), false, editor_.active_node() >= 0)) frame_object();
        if (ImGui::MenuItem("Only this object", keys(Command::OnlyThis), editor_.alone(), editor_.active_node() >= 0)) editor_.set_alone(!editor_.alone());
        ImGui::Separator();
        for (const auto& [label, key, projection] : {std::tuple{"Perspective", keys(Command::Orthographic), Projection::Perspective}, std::tuple{"Orthographic", keys(Command::Orthographic), Projection::Orthographic}, std::tuple{"Isometric", "", Projection::Isometric}})
            if (ImGui::MenuItem(label, key, view_.camera.projection == projection)) view_.camera.projection = projection;
        ImGui::Separator();
        ImGui::MenuItem("Ground", nullptr, &editor_.ground);
        ImGui::SetItemTooltip("Height 0 of the scene. The red line is X, the green one is Y, and they cross at 0, 0");
        ImGui::MenuItem("Walls", nullptr, &editor_.walls);
        ImGui::MenuItem("Voxel edges", nullptr, &view_options_.show_edges);
        ImGui::MenuItem("View cube", nullptr, &view_.show_cube);
        ImGui::SetItemTooltip("Click a side of it to look from there");
        ImGui::SeparatorText("Panels");
        panel_choices();
        if (ImGui::MenuItem("Reset panels")) {
            hidden_panels_.clear();
            keep_hidden_panels();
            reset_docks();
        }
        ImGui::SetItemTooltip("Shows all panels in their usual places");
        ImGui::Separator();
        if (ImGui::BeginMenu("Navigation")) {
            view_.style_menu(host_);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Interface size")) {
            for (const int percent : kInterfaceSizes)
                if (ImGui::MenuItem((std::to_string(percent) + "%").c_str(), nullptr, percent == std::lround(interface_size_ * 100.0f))) set_interface_size(percent);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    for (const auto& [label, mode] : {std::pair{"Sculpt", Mode::Sculpt}, std::pair{"Render", Mode::Render}}) {
        if (choice(label, editor_.mode == mode)) set_mode(mode);
    }
    ImGui::EndMainMenuBar();
}

// The menu stays open, so that several can be changed at once.
void App::panel_choices() {
    ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
    const std::span<const char* const> names = editor_.mode == Mode::Render ? std::span<const char* const>(panels::kRenderPage) : panels::kSculpt;
    for (const char* name : names) {
        const bool shown = !hidden_panels_.contains(name);
        if (!ImGui::MenuItem((std::string(name) + "##panel").c_str(), nullptr, shown)) continue;
        if (shown) hidden_panels_.insert(name);
        else hidden_panels_.erase(name);
        if (name == panels::kColor) color_first_ = !shown;
        keep_hidden_panels();
    }
    ImGui::PopItemFlag();
}

void App::invert_selection() {
    if (arranging()) editor_.invert_selected_nodes();
    else editor_.invert_selection();
}

void App::choose_tool(Tool tool) {
    editor_.brush.tool = tool;
    if (is_brush(tool)) last_brush_ = tool;
}

// Actions and new objects only mean something with a brush in hand.
void App::take_brush() {
    if (!is_brush(editor_.brush.tool)) editor_.brush.tool = last_brush_;
}

void App::toggle_moving() { choose_tool(arranging() ? last_brush_ : Tool::Object); }

void App::choose_action(Action action) {
    editor_.brush.action = action;
    take_brush();
}

void App::sculpt_tools() {
    BrushSettings& b = editor_.brush;
    if (!begin_groups(174.0f)) return;
    next_group();
    ImGui::SeparatorText("Action");
    const float quarter = column_width(4), third = column_width(3);
    for (size_t i = 0; i < kActions.size(); ++i) {
        const ActionEntry& e = kActions[i];
        if (i > 0) ImGui::SameLine();
        if (tool_tile(e.icon, e.label, is_brush(b.tool) && b.action == e.action, quarter)) choose_action(e.action);
        ImGui::SetItemTooltip("%s", keys_.help(e.help, e.command).c_str());
    }
    const auto tiles = [&](std::span<const ToolEntry> entries) {
        for (size_t i = 0; i < entries.size(); ++i) {
            const ToolEntry& e = entries[i];
            if (i % 3) ImGui::SameLine();
            if (tool_tile(e.icon, e.label, b.tool == e.tool, third)) choose_tool(e.tool);
            ImGui::SetItemTooltip("%s", keys_.help(e.help, e.command).c_str());
        }
    };
    ImGui::SeparatorText("Brush");
    tiles(kBrushes);
    if (b.tool == Tool::Pen || b.tool == Tool::Line) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##size", &b.size, 1, 32, "Size %d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::Checkbox("Round", &b.ball);
    }
    if (b.tool == Tool::Box) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##depth", &b.depth, 1, 64, "Layers %d", ImGuiSliderFlags_AlwaysClamp);
    }
    const bool draws = b.tool <= Tool::Region && (b.action == Action::Attach || b.action == Action::Paint);
    if (draws) {
        bool pattern = b.fill == Fill::Pattern;
        if (ImGui::Checkbox("Fill with stamp", &pattern)) b.fill = pattern ? Fill::Pattern : Fill::Color;
        ImGui::SetItemTooltip("Repeat the stamp instead of using one color");
    }
    if (b.tool == Tool::Stamp || (draws && b.fill == Fill::Pattern)) {
        next_group();
        stamp_controls();
    }
    if (is_brush(b.tool) && b.action == Action::Script) {
        next_group();
        script_controls();
    }

    next_group();
    ImGui::SeparatorText("Select");
    tiles(kSelectors);
    ImGui::BeginDisabled(!editor_.has_selection());
    if (icon_button(Icon::Copy, (keys_.help("Copy", Command::Copy) + "##selection").c_str(), quarter)) editor_.copy();
    ImGui::SameLine();
    if (icon_button(Icon::Recolor, "Recolor", quarter)) editor_.recolor_selected();
    ImGui::SameLine();
    if (icon_button(Icon::Trash, "Delete (Del)##selection", quarter)) editor_.delete_selected();
    ImGui::SameLine();
    if (icon_button(Icon::Deselect, (keys_.help("Deselect", Command::Deselect) + "##selection").c_str(), quarter)) editor_.clear_selection();
    ImGui::EndDisabled();

    ImGui::SeparatorText("Mirror");
    for (const AxisButton& a : kAxes) {
        if (a.axis > 0) ImGui::SameLine();
        bool& on = b.mirror[static_cast<size_t>(a.axis)];
        if (choice((std::string(a.label) + "##mirror").c_str(), on, {third, 0.0f})) on = !on;
    }
    plane_controls();
    end_groups();
}

void App::plane_controls() {
    ImGui::SeparatorText("Work plane");
    std::optional<WorkPlane>& plane = editor_.plane;
    const float third = column_width(3);
    for (const AxisButton& a : kAxes) {
        if (a.axis > 0) ImGui::SameLine();
        const bool on = plane && plane->axis == a.axis;
        if (choice((std::string(a.label) + "##plane").c_str(), on, {third, 0.0f})) {
            if (on) plane.reset();
            else editor_.place_plane(a.axis);
        }
        ImGui::SetItemTooltip("A plane across %s to draw on in mid-air. Click again to remove it", a.label);
    }
    if (!plane) return;
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputInt("##plane at", &plane->at);
    ImGui::SetItemTooltip("Where the plane is along %s. Brushes draw on this layer", kAxes[static_cast<size_t>(plane->axis)].label);
    plane->at = std::clamp(plane->at, -kMaxModelSize, kMaxModelSize);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Clear");
    ImGui::SameLine();
    if (ImGui::Button("Above", {column_width(2), 0.0f})) editor_.clear_above_plane();
    explain("Removes everything in the object above this layer");
    ImGui::SameLine();
    if (ImGui::Button("Below", {-1.0f, 0.0f})) editor_.clear_below_plane();
    explain("Removes everything in the object below this layer");
}

void App::animation_panel() {
    if (icon_button(playing_ ? Icon::Stop : Icon::Play, playing_ ? "Stop" : "Play", 40.0f)) {
        playing_ = !playing_;
        play_time_ = editor_.frame();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80.0f);
    ImGui::SliderFloat("##rate", &frames_per_second_, 1.0f, 60.0f, "%.0f fps", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    int frame = editor_.frame();
    const int last = std::max(last_frame(editor_.document()), frame) + 8;
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderInt("##frame", &frame, 0, last, "Frame %d", ImGuiSliderFlags_AlwaysClamp)) editor_.set_frame(frame);
    if (editor_.active_node() < 0) return;
    key_marks(last);

    const Document& doc = editor_.document();
    const int node = editor_.selected_nodes().front(), active = editor_.active_node();
    const auto here = [&](const auto& keys) { return keys.size() > 1 && std::any_of(keys.begin(), keys.end(), [&](const auto& k) { return k.frame == editor_.frame(); }); };
    const bool position = here(transform_node(doc, node).keys), voxels = here(std::get<ShapeNode>(doc.nodes.at(transform_node(doc, active).child)).keys);
    const float third = column_width(3);
    if (icon_choice(Icon::KeyPosition, "Key position", position, third)) editor_.apply(with_transform_key(editor_.document(), node, editor_.frame()));
    explain("Remembers where the object is at this frame. Go to another frame, press it again and move the object");
    ImGui::SameLine();
    if (icon_choice(Icon::KeyVoxels, "Key voxels", voxels, third)) editor_.apply(with_model_key(editor_.document(), active, editor_.frame()));
    explain("Gives the object its own copy of the voxels from this frame on");
    ImGui::SameLine();
    ImGui::BeginDisabled(!position && !voxels);
    if (ImGui::Button("Remove key", {third, 0.0f})) {
        Document next = editor_.document();
        if (position) next = without_transform_key(next, node, editor_.frame());
        if (voxels) next = without_model_key(next, active, editor_.frame());
        editor_.apply(std::move(next));
    }
    explain("Removes the keys of the object at this frame");
    ImGui::EndDisabled();
}

// Below the frame slider just drawn, where its grab stands at each frame.
void App::key_marks(int last) const {
    constexpr float kHeight = 9.0f, kHalf = 4.0f, kEdge = 2.0f;
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    const float room = high.x - low.x - 2.0f * kEdge, grab = std::max(room / static_cast<float>(last + 1), ImGui::GetStyle().GrabMinSize), y = high.y + kHeight * 0.5f + 1.0f;
    const auto at = [&](int frame) { return low.x + kEdge + grab * 0.5f + (room - grab) * static_cast<float>(frame) / static_cast<float>(last); };
    ImGui::Dummy({0.0f, kHeight - ImGui::GetStyle().ItemSpacing.y});
    const Document& doc = editor_.document();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    if (const auto& keys = std::get<ShapeNode>(doc.nodes.at(transform_node(doc, editor_.active_node()).child)).keys; keys.size() > 1)
        for (const ModelKey& k : keys) draw.AddRectFilled({at(k.frame) - kHalf, y - kHalf}, {at(k.frame) + kHalf, y + kHalf}, ImGui::GetColorU32(ImGuiCol_Text));
    if (const auto& keys = transform_node(doc, editor_.selected_nodes().front()).keys; keys.size() > 1)
        for (const TransformKey& k : keys) draw.AddQuadFilled({at(k.frame), y - kHalf}, {at(k.frame) + kHalf, y}, {at(k.frame), y + kHalf}, {at(k.frame) - kHalf, y}, ImGui::GetColorU32(ImGuiCol_CheckMark));
}

std::optional<App::Dialog> App::due_dialog() const {
    if (!error_.empty()) return Dialog{"Something went wrong", &App::message_dialog};
    if (backup_.is_left_over()) return Dialog{"Unsaved work found", &App::recovery_dialog};
    if (pending_) return Dialog{"Unsaved changes", &App::unsaved_dialog};
    if (question_) return Dialog{question_->title, &App::question_dialog};
    if (importing_) return Dialog{"Add file", &App::import_dialog};
    if (choosing_keys_) return Dialog{"Shortcuts", &App::keys_dialog};
    if (games_.is_open()) return Dialog{"For games", &App::games_dialog};
    return std::nullopt;
}

void App::dialogs() {
    const auto due = due_dialog();
    if (!due) return;
    if (!ImGui::IsPopupOpen(due->name)) ImGui::OpenPopup(due->name);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(due->name, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    guarded_ui([&] { (this->*due->content)(); });
    ImGui::EndPopup();
}

void App::message_dialog() {
    ImGui::PushTextWrapPos(420.0f);
    ImGui::TextUnformatted(error_.c_str());
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Close", {120.0f, 0.0f}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        error_.clear();
        ImGui::CloseCurrentPopup();
    }
}

void App::unsaved_dialog() {
    ImGui::TextUnformatted("Save the current scene first?");
    const auto finish = [&](bool run) {
        const std::function<void()> action = std::exchange(pending_, nullptr);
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
}

void App::question_dialog() {
    ImGui::TextUnformatted(question_->text.c_str());
    const bool yes = ImGui::Button(question_->yes, {150.0f, 0.0f});
    ImGui::SameLine();
    const bool no = ImGui::Button(question_->no, {150.0f, 0.0f}) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (!yes && !no) return;
    const std::function<void()> action = std::exchange(question_, std::nullopt)->action;
    ImGui::CloseCurrentPopup();
    if (yes) action();
}

void App::games_dialog() { export_game(games_.draw(ui_)); }

void App::recovery_dialog() {
    const std::filesystem::path original = from_utf8(host_.load_setting("backup_of"));
    ImGui::TextUnformatted("Voxeler stopped before this was saved:");
    ImGui::Text("%s, %s", original.empty() ? "untitled" : to_utf8(original.filename()).c_str(), backup_.age().c_str());
    if (ImGui::Button("Open it", {150.0f, 0.0f})) {
        ImGui::CloseCurrentPopup();
        guarded([&] { load_backup(original); });
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete it", {150.0f, 0.0f})) {
        ImGui::CloseCurrentPopup();
        guarded([&] { backup_.discard(); });
    }
}

void App::keys_dialog() {
    constexpr float kColumn = 300.0f, kKeys = 130.0f;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const bool waiting = keys_for_.has_value(), escape = ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (waiting) take_keys();
    if (ImGui::BeginChild("commands", {std::min(3.0f * kColumn + 60.0f, screen.x * 0.9f), std::min(600.0f, screen.y * 0.75f)}) && begin_groups(kColumn)) {
        const char* section = "";
        for (int i = 0; i < static_cast<int>(Command::Count); ++i) {
            const Command command = static_cast<Command>(i);
            const CommandInfo& info = info_of(command);
            if (command == Command::New || command == Command::Add || command == Command::MoveObjects) next_group();
            if (std::string(section) != info.section) ImGui::SeparatorText(section = info.section);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(info.name);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - kKeys);
            const bool chosen = keys_for_ == command;
            if (choice(((chosen ? "Press keys" : keys_.text(command)) + "##" + info.name).c_str(), chosen, {kKeys, 0.0f})) {
                keys_for_ = command;
                keys_note_.clear();
            }
        }
        end_groups();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("%s", !keys_note_.empty() ? keys_note_.c_str() : (keys_for_ ? "Backspace leaves it without keys, Escape cancels" : "Click one to change it"));
    if (ImGui::Button("Reset all", {120.0f, 0.0f})) {
        keys_.reset();
        keys_for_.reset();
        keys_note_ = "All as they were at first";
        guarded([&] { host_.save_setting("shortcuts", keys_.saved()); });
    }
    ImGui::SameLine();
    if (ImGui::Button("Close", {120.0f, 0.0f}) || (escape && !waiting)) {
        choosing_keys_ = false;
        keys_for_.reset();
        keys_note_.clear();
        ImGui::CloseCurrentPopup();
    }
}

void App::take_keys() {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) return keys_for_.reset();
    ImGuiKeyChord chord = ImGuiKey_None;
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
        if (is_free_key(static_cast<ImGuiKey>(k)) && ImGui::IsKeyPressed(static_cast<ImGuiKey>(k), false)) chord = k | ImGui::GetIO().KeyMods;
    if (chord == ImGuiKey_None && !ImGui::IsKeyPressed(ImGuiKey_Backspace)) return;
    const Command command = *keys_for_;
    keys_for_.reset();
    for (const Command lost : keys_.set(command, chord)) keys_note_ += (keys_note_.empty() ? "Taken from: " : ", ") + std::string(info_of(lost).name);
    guarded([&] { host_.save_setting("shortcuts", keys_.saved()); });
}

void App::import_dialog() {
    const auto finish = [&](const std::function<void(const std::filesystem::path&)>& action) {
        const std::filesystem::path path = *std::exchange(importing_, std::nullopt);
        ImGui::CloseCurrentPopup();
        guarded([&] { action(path); });
    };
    ImGui::TextUnformatted(to_utf8(importing_->filename()).c_str());
    const ImVec2 wide{260.0f, 0.0f};
    ImGui::PushItemWidth(wide.x);
    if (extension_of(*importing_) == ".png") {
        ImGui::SliderInt("##relief", &relief_height_, 1, 256, "Up to %d high", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::Button("Height map", wide)) finish([&](const auto& path) { import_voxels(voxels_from_heights(read_image(path), relief_height_), path); });
        else if (ImGui::Button("Upright picture", wide)) finish([&](const auto& path) { import_voxels(voxels_from_picture(read_image(path)), path); });
        else if (ImGui::Button("Palette", wide)) finish([&](const auto& path) { use_picture_palette(read_image(path)); });
        else if (ImGui::Button("Cancel", wide) || ImGui::IsKeyPressed(ImGuiKey_Escape)) finish([](const auto&) {});
    } else if (extension_of(*importing_) == ".obj") {
        ImGui::SliderInt("##mesh", &mesh_size_, 1, kMaxMeshSide, "Longest side %d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
        ImGui::Checkbox("Fill the inside", &mesh_solid_);
        ImGui::SetItemTooltip("Otherwise only its surface becomes voxels. A mesh with holes is not filled");
        const float half = (wide.x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (choice("Y is up", mesh_y_up_, {half, 0.0f})) mesh_y_up_ = true;
        ImGui::SetItemTooltip("Usual for this kind of file. Choose the other one if the mesh lies on its side");
        ImGui::SameLine();
        if (choice("Z is up", !mesh_y_up_, {half, 0.0f})) mesh_y_up_ = false;
        if (ImGui::Button("Add mesh", wide)) finish([&](const auto& path) { import_mesh(path); });
        else if (ImGui::Button("Cancel", wide) || ImGui::IsKeyPressed(ImGuiKey_Escape)) finish([](const auto&) {});
    } else {
        ImGui::SliderInt("##cloud", &cloud_size_, 0, 1024, cloud_size_ == 0 ? "Keep coordinates" : "Longest side %d", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::Button("Add points", wide)) finish([&](const auto& path) { import_points(path); });
        else if (ImGui::Button("Cancel", wide) || ImGui::IsKeyPressed(ImGuiKey_Escape)) finish([](const auto&) {});
    }
    ImGui::PopItemWidth();
}

bool App::reaches(Reach reach) const {
    if (reach == Reach::Everywhere) return true;
    if (editor_.mode != Mode::Sculpt) return false;
    switch (reach) {
        case Reach::AnObject: return editor_.active_node() >= 0;
        case Reach::Voxels: return editor_.active_node() >= 0 && !arranging();
        case Reach::Objects: return editor_.active_node() >= 0 && arranging();
        default: return true;
    }
}

void App::run(Command command) {
    BrushSettings& b = editor_.brush;
    switch (command) {
        case Command::New: return new_scene();
        case Command::Open: return open_dialog();
        case Command::Save: save(); return;
        case Command::SaveAs: save_as(); return;
        case Command::Undo: return editor_.undo();
        case Command::Redo:
        case Command::RedoToo: return editor_.redo();
        case Command::Cut: return editor_.cut();
        case Command::Copy: return editor_.copy();
        case Command::Paste: return editor_.paste();
        case Command::SelectAll: return editor_.select_all();
        case Command::Deselect: return editor_.clear_selection();
        case Command::Invert: return invert_selection();
        case Command::Smaller: b.size = std::max(1, b.size - 1); return;
        case Command::Larger: b.size = std::min(32, b.size + 1); return;
        case Command::MoveObjects: return toggle_moving();
        case Command::Duplicate: return editor_.duplicate_nodes(false);
        case Command::Group: return editor_.group_selected();
        case Command::Hide: return toggle_shown(editor_.selected_nodes());
        case Command::TurnX: return editor_.turn_nodes(quarter_turn(0));
        case Command::TurnY: return editor_.turn_nodes(quarter_turn(1));
        case Command::TurnZ: return editor_.turn_nodes(quarter_turn(2));
        case Command::Union:
            if (parts_of(editor_.document(), editor_.selected_nodes()).size() > 1) editor_.combine_selected(Boolean::Union);
            return;
        case Command::FrameAll: return frame_view();
        case Command::FrameObject: return frame_object();
        case Command::OnlyThis: return editor_.set_alone(!editor_.alone());
        case Command::Orthographic: return toggle_projection();
        default: break;
    }
    for (const ActionEntry& e : kActions)
        if (e.command == command) choose_action(e.action);
    for (const std::span<const ToolEntry> entries : {std::span<const ToolEntry>(kBrushes), std::span<const ToolEntry>(kSelectors)})
        for (const ToolEntry& e : entries)
            if (e.command == command) choose_tool(e.tool);
}

void App::shortcuts() {
    if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) cancel_drag();
    // A change is not finished as long as its slider is held.
    if (drag_ != Drag::None || ImGui::IsAnyItemActive()) return;
    for (int i = 0; i < static_cast<int>(Command::Count); ++i) {
        const Command command = static_cast<Command>(i);
        const ImGuiKeyChord chord = keys_.of(command);
        const CommandInfo& info = info_of(command);
        if (chord == ImGuiKey_None || !reaches(info.reach) || !ImGui::IsKeyChordPressed(chord, info.repeats ? ImGuiInputFlags_Repeat : ImGuiInputFlags_None)) continue;
        // One command can bring another within reach, such as moving objects.
        return run(command);
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl || io.KeySuper) return;
    for (int slot = 0; slot < 10; ++slot)
        if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_0 + slot), false)) recall_view(slot);
    if (reaches(Reach::AnObject)) object_keys();
}

void App::object_keys() {
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
        if (arranging()) editor_.delete_nodes();
        else editor_.delete_selected();
        return;
    }
    const int step = ImGui::GetIO().KeyShift ? 8 : 1;
    for (const auto& [key, delta] : {std::pair{ImGuiKey_LeftArrow, Vec3i{-1, 0, 0}}, std::pair{ImGuiKey_RightArrow, Vec3i{1, 0, 0}}, std::pair{ImGuiKey_UpArrow, Vec3i{0, 1, 0}},
                                     std::pair{ImGuiKey_DownArrow, Vec3i{0, -1, 0}}, std::pair{ImGuiKey_PageUp, Vec3i{0, 0, 1}}, std::pair{ImGuiKey_PageDown, Vec3i{0, 0, -1}}}) {
        if (!ImGui::IsKeyPressed(key)) continue;
        if (arranging()) editor_.move_nodes(delta * step);
        else editor_.nudge(delta * step);
    }
}

}  // namespace vxl
