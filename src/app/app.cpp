#include "app.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

#include <imgui_internal.h>

#include "core/paths.hpp"
#include "workspace.hpp"

namespace vxl {
namespace {

constexpr unsigned kCursor = IM_COL32(255, 210, 130, 230), kAccentLine = IM_COL32(247, 173, 66, 220), kSelectionLine = IM_COL32(255, 176, 48, 255), kShadowLine = IM_COL32(12, 13, 16, 200);
constexpr ImGuiWindowFlags kView = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse;

void apply_theme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0.0f;
    s.FrameRounding = 5.0f;
    s.GrabRounding = 5.0f;
    s.PopupRounding = 7.0f;
    s.WindowBorderSize = 0.0f;
    s.FramePadding = {8.0f, 5.0f};
    s.ItemSpacing = {7.0f, 6.0f};
    s.WindowPadding = {11.0f, 10.0f};
    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.TabRounding = 4.0f;
    s.TabBarBorderSize = 0.0f;
    s.DockingSeparatorSize = 3.0f;
    const auto set = [&](ImGuiCol slot, float r, float g, float b, float a = 1.0f) { s.Colors[slot] = {r, g, b, a}; };
    set(ImGuiCol_Text, 0.90f, 0.91f, 0.93f);
    set(ImGuiCol_TextDisabled, 0.56f, 0.59f, 0.65f);
    set(ImGuiCol_WindowBg, 0.135f, 0.145f, 0.17f);
    set(ImGuiCol_MenuBarBg, 0.105f, 0.115f, 0.135f);
    set(ImGuiCol_TitleBg, 0.105f, 0.115f, 0.135f);
    set(ImGuiCol_TitleBgActive, 0.105f, 0.115f, 0.135f);
    set(ImGuiCol_ModalWindowDimBg, 0.0f, 0.0f, 0.0f, 0.45f);
    set(ImGuiCol_PopupBg, 0.16f, 0.17f, 0.20f);
    set(ImGuiCol_FrameBg, 0.20f, 0.215f, 0.25f);
    set(ImGuiCol_FrameBgHovered, 0.25f, 0.27f, 0.31f);
    set(ImGuiCol_FrameBgActive, 0.29f, 0.31f, 0.36f);
    set(ImGuiCol_Button, 0.21f, 0.225f, 0.265f);
    set(ImGuiCol_ButtonHovered, 0.28f, 0.30f, 0.35f);
    set(ImGuiCol_ButtonActive, 0.85f, 0.55f, 0.18f);
    set(ImGuiCol_Header, 0.55f, 0.37f, 0.15f);
    set(ImGuiCol_HeaderHovered, 0.29f, 0.31f, 0.36f);
    set(ImGuiCol_HeaderActive, 0.70f, 0.46f, 0.16f);
    set(ImGuiCol_CheckMark, 0.97f, 0.68f, 0.26f);
    set(ImGuiCol_SliderGrab, 0.90f, 0.61f, 0.22f);
    set(ImGuiCol_SliderGrabActive, 0.99f, 0.74f, 0.34f);
    set(ImGuiCol_Separator, 0.24f, 0.255f, 0.30f);
    set(ImGuiCol_SeparatorHovered, 0.80f, 0.53f, 0.19f);
    set(ImGuiCol_SeparatorActive, 0.98f, 0.70f, 0.30f);
    set(ImGuiCol_Tab, 0.105f, 0.115f, 0.135f);
    set(ImGuiCol_TabHovered, 0.29f, 0.31f, 0.36f);
    set(ImGuiCol_TabDimmed, 0.105f, 0.115f, 0.135f);
    for (const ImGuiCol c : {ImGuiCol_TabSelected, ImGuiCol_TabDimmedSelected}) set(c, 0.135f, 0.145f, 0.17f);
    for (const ImGuiCol c : {ImGuiCol_TabSelectedOverline, ImGuiCol_TabDimmedSelectedOverline}) set(c, 0.0f, 0.0f, 0.0f, 0.0f);
    set(ImGuiCol_DockingPreview, 0.97f, 0.68f, 0.26f, 0.45f);
    set(ImGuiCol_ResizeGrip, 0.24f, 0.255f, 0.30f);
    set(ImGuiCol_ResizeGripHovered, 0.80f, 0.53f, 0.19f);
    set(ImGuiCol_ResizeGripActive, 0.98f, 0.70f, 0.30f);
}

platform::Cursor cursor_for(ImGuiMouseCursor cursor) {
    switch (cursor) {
        case ImGuiMouseCursor_TextInput: return platform::Cursor::Text;
        case ImGuiMouseCursor_Hand: return platform::Cursor::Hand;
        case ImGuiMouseCursor_ResizeAll: return platform::Cursor::Move;
        case ImGuiMouseCursor_ResizeNS: return platform::Cursor::ResizeVertical;
        case ImGuiMouseCursor_ResizeEW: return platform::Cursor::ResizeHorizontal;
        case ImGuiMouseCursor_ResizeNESW: return platform::Cursor::ResizeRising;
        case ImGuiMouseCursor_ResizeNWSE: return platform::Cursor::ResizeFalling;
        default: return platform::Cursor::Arrow;
    }
}

}  // namespace

App::App(gpu::Device& device, platform::Host& host)
    : device_(device), host_(host), ui_(device, host), renderer_(device, gpu::Format::RGBA8), editor_(App::fresh_document()) {
    apply_theme();
    guarded([&] {
        if (const std::string layout = host_.load_layout(); !layout.empty()) restore_layout(layout);
    });
    editor_.brush.color = 82;
    use_script(script_library().front().name, script_library().front().source);
    frame_view();
    update_title();
}

void App::guarded(const std::function<void()>& action) {
    try {
        action();
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}

void App::guarded_ui(const std::function<void()>& action) {
    ImGuiErrorRecoveryState before;
    ImGui::ErrorRecoveryStoreState(&before);
    try {
        action();
    } catch (const std::exception& e) {
        error_ = e.what();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigErrorRecoveryEnableAssert = io.ConfigErrorRecoveryEnableTooltip = io.ConfigErrorRecoveryEnableDebugLog = false;
        ImGui::ErrorRecoveryTryToRecoverState(&before);
        io.ConfigErrorRecoveryEnableAssert = io.ConfigErrorRecoveryEnableTooltip = io.ConfigErrorRecoveryEnableDebugLog = true;
    }
}

void App::handle(const platform::Event& event) {
    ui_.feed(event);
    if (const auto* drop = std::get_if<platform::FileDrop>(&event)) {
        const std::filesystem::path path = drop->path;
        guarded([&] { load_file(path); });
    }
    if (std::holds_alternative<platform::QuitRequest>(event)) confirm_discard([this] { finished_ = true; });
}

void App::confirm_discard(std::function<void()> action) {
    if (editor_.modified()) pending_ = std::move(action);
    else action();
}

void App::update_title() {
    const std::string title = (path_.empty() ? "untitled" : to_utf8(path_.filename())) + (editor_.modified() ? " (edited)" : "") + " - Voxeler";
    if (title == title_) return;
    title_ = title;
    host_.set_title(title);
}

void App::frame_view() {
    const Document& doc = editor_.document();
    std::optional<WorldBounds> all;
    for (const Instance& i : flatten(doc, editor_.frame())) {
        const WorldBounds b = instance_bounds(doc, i);
        all = all ? WorldBounds{min(all->lo, b.lo), max(all->hi, b.hi)} : b;
    }
    if (all) camera_ = framed(camera_, to_float(all->lo), to_float(all->hi));
}

void App::frame_object() {
    if (const auto b = editor_.selected_bounds()) camera_ = framed(camera_, to_float(b->lo), to_float(b->hi));
}

std::optional<Camera> App::stored_view(int slot) const {
    for (const CameraSlot& c : editor_.document().cameras)
        if (c.id == slot) return camera_from(c.attributes);
    return std::nullopt;
}

void App::store_view(int slot) {
    Document doc = editor_.document();
    auto it = std::find_if(doc.cameras.begin(), doc.cameras.end(), [&](const CameraSlot& c) { return c.id == slot; });
    if (it == doc.cameras.end()) it = doc.cameras.insert(it, {slot, {}});
    Camera view = camera_;
    if (editor_.mode == Mode::Render) view.field_of_view = render_settings_from(doc.render_objects).field_of_view;
    it->attributes = with_camera(it->attributes, view);
    editor_.apply(std::move(doc));
}

void App::recall_view(int slot) {
    const std::optional<Camera> view = stored_view(slot);
    if (!view) return;
    camera_ = *view;
    if (editor_.mode != Mode::Render) return;
    Document doc = editor_.document();
    RenderSettings settings = render_settings_from(doc.render_objects);
    if (std::abs(settings.field_of_view - view->field_of_view) < 0.01f) return;
    settings.field_of_view = view->field_of_view;
    doc.render_objects = with_render_settings(doc.render_objects, settings);
    editor_.apply(std::move(doc));
}

void App::toggle_projection() { camera_.projection = camera_.projection == Projection::Perspective ? Projection::Orthographic : Projection::Perspective; }

bool App::frame(const gpu::TexturePtr& backbuffer, const platform::FrameInfo& info) {
    if (playing_) {
        play_time_ += info.seconds * static_cast<double>(frames_per_second_);
        editor_.set_frame(static_cast<int>(play_time_) % (last_frame(editor_.document()) + 1));
    }
    // Exports use the time a display would otherwise sit idle.
    if (info.seconds < 0.020) samples_per_frame_ = std::min(samples_per_frame_ * 2, 32);
    if (info.seconds > 0.060) samples_per_frame_ = std::max(samples_per_frame_ / 2, 1);
    ui_.begin_frame(info);
    ImGui::GetBackgroundDrawList()->AddRectFilled({0.0f, 0.0f}, {info.width, info.height}, IM_COL32(28, 30, 35, 255));
    guarded_ui([&] { menu_bar(); });
    const FreeSpace free = dock_space(editor_.mode);
    const auto panel = [&](const char* name, void (App::*content)()) {
        if (ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoCollapse)) guarded_ui([&] { (this->*content)(); });
        ImGui::End();
    };
    if (editor_.mode == Mode::Render) {
        panel(panels::kRender, &App::render_inspector);
    } else {
        panel(panels::kTools, &App::sculpt_tools);
        panel(panels::kObjects, &App::objects_panel);
        panel(panels::kProperties, &App::properties_panel);
        panel(panels::kColor, &App::color_panel);
        panel(panels::kPalette, &App::palette_panel);
        if (animation_open_ || last_frame(editor_.document()) > 0) panel(panels::kTimeline, &App::timeline);
    }
    guarded_ui([&] { view_panel(free.origin, free.size, info.scale); });
    if (!ImGui::GetIO().WantTextInput) guarded([&] { shortcuts(); });
    guarded_ui([&] { script_window(); });
    dialogs();
    import_dialog();
    update_title();
    guarded([&] { draw_view(); });
    ui_.end_frame(backbuffer);
    guarded([&] { keep_layout(); });
    if (const int cursor = ImGui::GetMouseCursor(); cursor != cursor_) {
        cursor_ = cursor;
        host_.set_cursor(cursor_for(cursor));
    }

    const bool sampling = editor_.mode == Mode::Render && (exporting_ || renderer_.samples() < max_samples_);
    return playing_ || sampling || drag_ != Drag::None;
}

void App::keep_layout() {
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantSaveIniSettings && !finished_) return;
    io.WantSaveIniSettings = false;
    host_.save_layout(saved_layout());
}

void App::sync_scene() {
    if (synced_revision_ == editor_.revision() && synced_mode_ == editor_.mode) return;
    if (synced_mode_ != editor_.mode) shown_.clear();
    // Recorded first, so a scene that cannot be shown reports its error once.
    synced_revision_ = editor_.revision();
    synced_mode_ = editor_.mode;
    if (editor_.mode == Mode::Render) sync_whole_scene();
    else sync_sculpt();
    renderer_.set_colors(map_, editor_.document().palette, editor_.document().materials);
}

std::vector<App::Placed> App::placed(std::span<const Instance> instances) const {
    std::vector<Placed> out;
    for (const Instance& i : instances)
        if (i.visible) out.push_back({i, editor_.document().models[static_cast<size_t>(i.model)]});
    return out;
}

void App::sync_whole_scene() {
    const Document& doc = editor_.document();
    const std::vector<Instance> instances = flatten(doc, editor_.frame());
    std::vector<Placed> now = placed(instances);
    if (now == shown_ && !now.empty()) return;
    shown_ = std::move(now);
    map_ = brickmap_of_instances(doc, instances);
    renderer_.set_voxels(map_);
}

// The edited object has a map of its own, so a stroke never rebuilds the rest of the scene.
void App::sync_sculpt() {
    const Document& doc = editor_.document();
    std::vector<Placed> others = placed(editor_.others());
    if (others != shown_others_) {
        shown_others_ = std::move(others);
        renderer_.set_surroundings(brickmap_of_instances(doc, editor_.others()));
    }
    const auto& active = editor_.active();
    const WorldBounds box = active ? instance_bounds(doc, *active) : WorldBounds{};
    box_low_ = box.lo;
    box_high_ = box.hi;
    std::vector<Placed> now = active ? placed(std::span(&*active, 1)) : std::vector<Placed>{};
    const bool marked = editor_.has_selection();
    const bool only_moved = !now.empty() && !shown_.empty() && !marked && !shown_marked_ && now[0].model == shown_[0].model && now[0].instance.transform.rotation == shown_[0].instance.transform.rotation;
    shown_ = std::move(now);
    shown_marked_ = marked;
    if (only_moved) {
        map_.origin = box.lo;
        renderer_.set_origin(box.lo);
        return;
    }
    map_ = shown_.empty() ? brickmap_of_instances(doc, {}) : brickmap_of_instance(doc, *active, editor_.selection_mask());
    renderer_.set_voxels(map_);
}

void App::sync_render() {
    RenderSettings settings = render_settings_from(editor_.document().render_objects);
    Camera shot = camera_;
    shot.field_of_view = settings.field_of_view;
    if (exporting_) {
        shot = exporting_->shots[exporting_->done].camera;
        if (exporting_->transparent) settings.backdrop = Backdrop::Transparent;
        renderer_.resize_render(exporting_->width, exporting_->height);
    } else {
        renderer_.resize_render(std::max(1, static_cast<int>(view_size_.x)), std::max(1, static_cast<int>(view_size_.y)));
    }
    if (shot != rendered_camera_ || settings != rendered_settings_) renderer_.restart_render();
    rendered_camera_ = shot;
    rendered_settings_ = settings;
    const int wanted = exporting_ ? exporting_->samples : max_samples_;
    const int count = std::min(wanted - renderer_.samples(), exporting_ ? samples_per_frame_ : 1);
    for (int i = 0; i < count; ++i) renderer_.add_sample(shot, settings);
    renderer_.draw_render(view_texture_, settings, denoise_, Transparency::Checkerboard);
    if (exporting_ && renderer_.samples() >= wanted) finish_shot();
}

void App::draw_view() {
    if (!view_texture_) return;
    sync_scene();
    if (editor_.mode == Mode::Render) {
        sync_render();
        return;
    }
    EditViewOptions options = view_options_;
    options.show_walls = view_options_.show_walls && editor_.active_node() >= 0;
    // Objects under edit stand out. While arranging, all count the same.
    options.fade_surroundings = arranging() ? 0.0f : 0.4f;
    renderer_.draw_edit_view(view_texture_, camera_, box_low_, box_high_, options);
}

ImVec2 App::to_view(ImVec2 p) const { return {(p.x - view_origin_.x) / view_size_.x * 2.0f - 1.0f, 1.0f - (p.y - view_origin_.y) / view_size_.y * 2.0f}; }
ImVec2 App::to_screen(const ScreenPoint& p) const {
    return {view_origin_.x + (p.x + 1.0f) * 0.5f * view_size_.x, view_origin_.y + (1.0f - p.y) * 0.5f * view_size_.y};
}

void App::view_panel(ImVec2 origin, ImVec2 size, float scale) {
    if (size.x < 16.0f || size.y < 16.0f) return;
    view_origin_ = origin;
    view_size_ = size;
    const Vec3i pixels{static_cast<int>(size.x * scale), static_cast<int>(size.y * scale), 1};
    if (!view_texture_ || view_texture_->desc().size != pixels) view_texture_ = device_.create_texture({pixels, gpu::Format::RGBA8, false, true});
    view_ = camera_frame(camera_, size.x / size.y);

    ImGui::SetNextWindowPos(view_origin_);
    ImGui::SetNextWindowSize(view_size_);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    if (ImGui::Begin("view", nullptr, kView)) {
        ImGui::GetWindowDrawList()->AddImage(ui_.show(view_texture_), view_origin_, {origin.x + size.x, origin.y + size.y});
        ImGui::InvisibleButton("surface", view_size_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        view_input(ImGui::IsItemHovered());
        view_overlay();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

int App::hovered_axis() const {
    const auto bounds = editor_.selected_bounds();
    if (!arranging() || !bounds) return -1;
    const Vec3f center = to_float(bounds->lo + bounds->hi) * 0.5f;
    const float reach = (view_.orthographic ? length(view_.up) : length(view_.eye - center) * length(view_.up)) * 0.28f;
    const ImVec2 m = ImGui::GetIO().MousePos;
    int best = -1;
    float nearest = 9.0f;
    for (int a = 0; a < 3; ++a) {
        const ScreenPoint p0 = project(view_, center), p1 = project(view_, center + to_float(unit_axis(a)) * reach);
        if (!p0.in_front || !p1.in_front) continue;
        const ImVec2 s0 = to_screen(p0), s1 = to_screen(p1);
        const float dx = s1.x - s0.x, dy = s1.y - s0.y, squared = dx * dx + dy * dy;
        if (squared < 16.0f) continue;
        const float t = std::clamp(((m.x - s0.x) * dx + (m.y - s0.y) * dy) / squared, 0.25f, 1.15f);
        const float distance = std::hypot(m.x - s0.x - dx * t, m.y - s0.y - dy * t);
        if (distance < nearest) nearest = distance, best = a;
    }
    return best;
}

void App::cancel_drag() {
    editor_.cancel_stroke();
    editor_.cancel_draft();
    drag_ = Drag::None;
}

void App::press_left(const Ray& ray) {
    const ImGuiIO& io = ImGui::GetIO();
    const Tool tool = editor_.brush.tool;
    const bool selects = tool == Tool::SelectArea || tool == Tool::SelectRegion || tool == Tool::SelectColor;
    combine_ = io.KeyShift ? Combine::Add : (io.KeyAlt ? Combine::Subtract : Combine::Replace);
    if (editor_.mode == Mode::Render) {
        drag_ = Drag::Orbit;
    } else if (tool == Tool::Object) {
        press_object(ray);
    } else if (tool == Tool::PickColor || (io.KeyAlt && !selects)) {
        if (const auto color = editor_.color_at(ray)) editor_.brush.color = *color;
    } else if (tool == Tool::SelectArea) {
        drag_ = Drag::Marquee;
    } else if (const auto other = editor_.object_under(ray)) {
        editor_.select_node(*other, false);
    } else if (selects) {
        if (editor_.active_node() < 0) return;
        const VoxelModel& model = editor_.model();
        const auto hit = raycast(model, model_ray(*editor_.active(), model.size(), ray));
        if (!hit) editor_.clear_selection();
        else editor_.select(tool == Tool::SelectRegion ? region_cells(model, hit->cell) : color_cells(model, model.at(hit->cell)), combine_);
    } else {
        editor_.begin_stroke(ray);
        if (editor_.stroking()) drag_ = Drag::Tool;
    }
}

void App::press_object(const Ray& ray) {
    const ImGuiIO& io = ImGui::GetIO();
    const auto bounds = editor_.selected_bounds();
    drag_axis_ = hovered_axis();
    if (drag_axis_ >= 0 && bounds) {
        drag_anchor_ = to_float(bounds->lo + bounds->hi) * 0.5f;
        drag_offset_ = distance_along_axis(drag_anchor_, to_float(unit_axis(drag_axis_)), ray);
        drag_ = Drag::NodesOnAxis;
        return;
    }
    const auto hit = editor_.pick(ray);
    if (!hit) return;
    const int leaf = hit->instance.node, node = io.KeyAlt ? leaf : top_level_node(editor_.document(), leaf);
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        editor_.select_node(leaf, false);
        choose_tool(last_brush_);
        return;
    }
    const auto& selected = editor_.selected_nodes();
    if (io.KeyShift || std::find(selected.begin(), selected.end(), node) == selected.end()) editor_.select_node(node, io.KeyShift);
    editor_.set_active(leaf);
    drag_anchor_ = ray.origin + ray.direction * hit->voxel.distance;
    drag_ = Drag::NodesOnGround;
}

void App::view_input(bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsMousePosValid()) return;
    const ImVec2 at = to_view(io.MousePos);
    const Ray ray = camera_ray(view_, at.x, at.y);
    Camera& cam = camera_;

    if (hovered && io.MouseWheel != 0.0f) cam.distance = std::clamp(cam.distance * std::pow(0.9f, io.MouseWheel), 1.0f, 8000.0f);

    if (hovered && drag_ == Drag::None) {
        const bool pan_key = ImGui::IsKeyDown(ImGuiKey_Space);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (pan_key && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) || (io.KeyShift && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
            drag_ = Drag::Pan;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            drag_ = Drag::Orbit;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            press_left(ray);
        }
        drag_start_ = last_pointer_ = io.MousePos;
    }

    const float dx = io.MousePos.x - last_pointer_.x, dy = io.MousePos.y - last_pointer_.y;
    const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    switch (drag_) {
        case Drag::None: break;
        case Drag::Orbit:
            cam.yaw -= dx * 0.008f;
            cam.pitch = std::clamp(cam.pitch + dy * 0.008f, -1.55f, 1.55f);
            break;
        case Drag::Pan: {
            const float reach = view_.orthographic ? 1.0f : cam.distance;
            cam.target = cam.target - view_.right * (dx * 2.0f / view_size_.x * reach) + view_.up * (dy * 2.0f / view_size_.y * reach);
            break;
        }
        case Drag::Tool: {
            // Fast drags skip pixels between frames, so walk the path.
            const int steps = std::max(1, static_cast<int>(std::hypot(dx, dy) / 4.0f));
            if (dx != 0.0f || dy != 0.0f)
                for (int i = 1; i <= steps; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(steps);
                    const ImVec2 p = to_view({last_pointer_.x + dx * t, last_pointer_.y + dy * t});
                    if (editor_.brush.tool == Tool::Pen || editor_.brush.tool == Tool::Stamp || i == steps) editor_.continue_stroke(camera_ray(view_, p.x, p.y));
                }
            break;
        }
        case Drag::Marquee: break;
        case Drag::NodesOnAxis: {
            const Vec3i axis = unit_axis(drag_axis_);
            const float moved = distance_along_axis(drag_anchor_, to_float(axis), ray) - drag_offset_;
            editor_.draft_move_nodes(axis * static_cast<int>(std::lround(moved)));
            break;
        }
        case Drag::NodesOnGround: {
            const bool dragged = std::hypot(io.MousePos.x - drag_start_.x, io.MousePos.y - drag_start_.y) > 4.0f;
            if (dragged && std::abs(ray.direction.z) > 1e-3f) {
                const float t = (drag_anchor_.z - ray.origin.z) / ray.direction.z;
                const Vec3f moved = ray.origin + ray.direction * t - drag_anchor_;
                if (t > 0.0f) editor_.draft_move_nodes({static_cast<int>(std::lround(moved.x)), static_cast<int>(std::lround(moved.y)), 0});
            }
            break;
        }
    }
    last_pointer_ = io.MousePos;

    if (drag_ != Drag::None && !held) {
        if (drag_ == Drag::Tool) editor_.end_stroke();
        if (drag_ == Drag::NodesOnAxis || drag_ == Drag::NodesOnGround) editor_.commit_draft();
        if (drag_ == Drag::Marquee && editor_.active_node() >= 0) {
            const ImVec2 a = to_view(drag_start_);
            editor_.select_area(view_, {a.x, a.y, at.x, at.y}, combine_);
        }
        drag_ = Drag::None;
    }
}

void App::outline_box(Vec3f low, Vec3f high, unsigned color, float thickness) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    std::array<ScreenPoint, 8> p;
    for (size_t i = 0; i < 8; ++i) p[i] = project(view_, {i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z});
    for (size_t i = 0; i < 8; ++i)
        for (const size_t bit : {size_t{1}, size_t{2}, size_t{4}})
            if (!(i & bit) && p[i].in_front && p[i | bit].in_front) draw->AddLine(to_screen(p[i]), to_screen(p[i | bit]), color, thickness);
}

const std::optional<WorldBounds>& App::selection_box() {
    if (selection_box_for_ != editor_.revision()) {
        selection_box_ = editor_.selection_box();
        selection_box_for_ = editor_.revision();
    }
    return selection_box_;
}

void App::view_overlay() {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const auto note = [&](const std::string& text) { draw->AddText({view_origin_.x + 12.0f, view_origin_.y + 10.0f}, IM_COL32(235, 238, 244, 220), text.c_str()); };
    if (editor_.mode == Mode::Render) {
        note(std::to_string(renderer_.samples()) + " / " + std::to_string(exporting_ ? exporting_->samples : max_samples_) + (exporting_ ? "  saving image " + std::to_string(exporting_->done + 1) + " of " + std::to_string(exporting_->shots.size()) : ""));
        return;
    }
    const auto& active = editor_.active();
    if (!active) return;
    const Vec3i size = editor_.size();
    note(label_of(active->node) + "   " + std::to_string(size.x) + " x " + std::to_string(size.y) + " x " + std::to_string(size.z) + (active->visible ? "" : "   hidden") + (editor_.alone() ? "   alone" : ""));
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (!arranging())
        if (const auto& box = selection_box()) {
            outline_box(to_float(box->lo), to_float(box->hi), kShadowLine, 5.0f);
            outline_box(to_float(box->lo), to_float(box->hi), kSelectionLine, 2.5f);
        }
    if (arranging()) {
        object_overlay();
        draw->AddText({view_origin_.x + 12.0f, view_origin_.y + 28.0f}, IM_COL32(170, 176, 188, 220), "Drag the object, or an arrow for one direction");
    } else if (drag_ == Drag::Marquee) {
        // Dear ImGui draws nothing when the corners are the wrong way round.
        const ImVec2 low = ImMin(drag_start_, mouse), high = ImMax(drag_start_, mouse);
        draw->AddRectFilled(low, high, IM_COL32(255, 176, 48, 44));
        draw->AddRect(low, high, kShadowLine, 0.0f, 5.0f);
        draw->AddRect(low, high, kSelectionLine, 0.0f, 2.5f);
    } else if (drag_ == Drag::None && ImGui::IsItemHovered()) {
        const ImVec2 at = to_view(mouse);
        brush_overlay(camera_ray(view_, at.x, at.y));
    }
}

void App::brush_overlay(const Ray& ray) {
    constexpr Vec3i one{1, 1, 1};
    const Tool tool = editor_.brush.tool;
    if (tool != Tool::PickColor && tool != Tool::SelectArea)
        if (const auto other = editor_.object_under(ray)) {
            if (const auto b = node_bounds(editor_.document(), *other, editor_.frame())) outline_box(to_float(b->lo), to_float(b->hi), IM_COL32(235, 238, 244, 170), 1.4f);
            return;
        }
    if (const auto box = editor_.stamp_bounds(ray)) outline_box(to_float(box->lo), to_float(box->hi + one), kCursor, 1.6f);
    const Editor::Footprint print = editor_.stamp_footprint(ray);
    for (const Vec3i c : print.cells) {
        const int axis = print.normal.x != 0 ? 0 : (print.normal.y != 0 ? 1 : 2);
        const Vec3i u = unit_axis((axis + 1) % 3), v = unit_axis((axis + 2) % 3), corner = c + max(print.normal, Vec3i{});
        std::array<ImVec2, 4> p;
        bool in_front = true;
        for (size_t i = 0; const Vec3i q : {corner, corner + u, corner + u + v, corner + v}) {
            const ScreenPoint s = project(view_, to_float(q));
            in_front = in_front && s.in_front;
            p[i++] = to_screen(s);
        }
        if (in_front) ImGui::GetWindowDrawList()->AddQuadFilled(p[0], p[1], p[2], p[3], IM_COL32(255, 225, 165, 120));
    }
    const Cells cells = editor_.hover_cells(ray);
    if (cells.size() <= 8) {
        for (const Vec3i c : cells) outline_box(to_float(c), to_float(c + one), kCursor, 1.6f);
        return;
    }
    Vec3i low = cells.front(), high = cells.front();
    for (const Vec3i c : cells) low = min(low, c), high = max(high, c);
    outline_box(to_float(low), to_float(high + one), kCursor, 1.6f);
}

void App::object_overlay() {
    const auto bounds = editor_.selected_bounds();
    if (!bounds) return;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    outline_box(to_float(bounds->lo), to_float(bounds->hi), kAccentLine, 1.6f);
    const Vec3f center = to_float(bounds->lo + bounds->hi) * 0.5f;
    const float reach = (view_.orthographic ? length(view_.up) : length(view_.eye - center) * length(view_.up)) * 0.28f;
    const int active = drag_ == Drag::NodesOnAxis ? drag_axis_ : (drag_ == Drag::None ? hovered_axis() : -1);
    constexpr std::array<unsigned, 3> colors{IM_COL32(232, 92, 92, 255), IM_COL32(110, 205, 120, 255), IM_COL32(96, 150, 245, 255)};
    for (int a = 0; a < 3; ++a) {
        const ScreenPoint p0 = project(view_, center), p1 = project(view_, center + to_float(unit_axis(a)) * reach);
        if (!p0.in_front || !p1.in_front) continue;
        const unsigned color = a == active ? IM_COL32(255, 235, 170, 255) : colors[static_cast<size_t>(a)];
        const ImVec2 from = to_screen(p0), to = to_screen(p1);
        const float x = to.x - from.x, y = to.y - from.y, seen = std::hypot(x, y);
        // An arrow pointing at the viewer has no direction to show.
        if (seen < 4.0f) continue;
        const ImVec2 along{x / seen, y / seen};
        draw->AddLine(from, to, color, 4.0f);
        draw->AddTriangleFilled({to.x + along.x * 15.0f, to.y + along.y * 15.0f}, {to.x - along.y * 8.0f, to.y + along.x * 8.0f}, {to.x + along.y * 8.0f, to.y - along.x * 8.0f}, color);
    }
}

}  // namespace vxl
