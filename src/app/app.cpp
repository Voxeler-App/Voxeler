#include "app.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <sstream>
#include <utility>

#include <imgui_internal.h>

#include "core/paths.hpp"
#include "render/image_io.hpp"
#include "widgets.hpp"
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
    : device_(device), host_(host), ui_(device, host), renderer_(device, gpu::Format::RGBA8), editor_(App::fresh_document()), backup_(host.own_folder() / "backup.vox") {
    apply_theme();
    guarded([&] { backup_.look_for_left_over(); });
    guarded([&] { load_interface_size(); });
    guarded([&] { load_navigation(); });
    read_keyboard();
    guarded([&] { keys_.restore(host_.load_setting("shortcuts")); });
    guarded([&] {
        std::istringstream recent(host_.load_setting("recent_files"));
        for (std::string name; std::getline(recent, name);) recent_.push_back(from_utf8(name));
    });
    guarded([&] {
        std::istringstream hidden(host_.load_setting("hidden_panels"));
        for (std::string name; std::getline(hidden, name);) hidden_panels_.insert(name);
    });
    guarded([&] {
        if (const std::string layout = host_.load_setting("layout"); !layout.empty()) restore_layout(layout);
    });
    editor_.brush.color = 82;
    use_script(script_library().front().name, script_library().front().source);
    frame_view();
    update_title();
}

void App::report(const std::string& problem) {
    if (error_.empty()) error_ = problem;
    else if (error_.find(problem) == std::string::npos) error_ += "\n\n" + problem;
}

void App::guarded(const std::function<void()>& action) {
    try {
        action();
    } catch (const std::exception& e) {
        report(e.what());
    }
}

void App::guarded_ui(const std::function<void()>& action) {
    ImGuiErrorRecoveryState before;
    const float alpha = ImGui::GetStyle().Alpha;
    ImGui::ErrorRecoveryStoreState(&before);
    try {
        action();
    } catch (const std::exception& e) {
        report(e.what());
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigErrorRecoveryEnableAssert = io.ConfigErrorRecoveryEnableTooltip = io.ConfigErrorRecoveryEnableDebugLog = false;
        ImGui::ErrorRecoveryTryToRecoverState(&before);
        // Leaving BeginDisabled(false) this way would make everything invisible.
        ImGui::GetStyle().Alpha = alpha;
        io.ConfigErrorRecoveryEnableAssert = io.ConfigErrorRecoveryEnableTooltip = io.ConfigErrorRecoveryEnableDebugLog = true;
    }
}

void App::handle(const platform::Event& event) {
    if (const auto* move = std::get_if<platform::PointerMove>(&event)) ui_.feed(platform::PointerMove{move->x / interface_size_, move->y / interface_size_});
    else ui_.feed(event);
    if (const auto* pinch = std::get_if<platform::Pinch>(&event)) pinch_ *= pinch->scale;
    if (const auto* wheel = std::get_if<platform::Wheel>(&event)) scrolled_by_ = wheel->source;
    // The keyboard layout may have changed meanwhile.
    if (const auto* focus = std::get_if<platform::FocusChange>(&event); focus && focus->focused) read_keyboard();
    if (const auto* drop = std::get_if<platform::FileDrop>(&event)) dropped_.push_back(drop->path);
    if (std::holds_alternative<platform::QuitRequest>(event)) confirm_discard([this] { quit(); });
}

void App::quit() {
    finished_ = true;
    // Without an answer about it, it is offered again next time.
    if (!backup_.is_left_over()) guarded([&] { backup_.discard(); });
}

void App::confirm_discard(std::function<void()> action) {
    const auto go_on = [this, action = std::move(action)] {
        if (exporting_ && !exporting_->path.empty()) confirm_stop(action);
        else action();
    };
    if (editor_.modified()) pending_ = go_on;
    else go_on();
}

void App::confirm_stop(std::function<void()> action) {
    const size_t all = exporting_->shots.size();
    const std::string text = all == 1 ? "The image is not finished yet." : std::to_string(exporting_->done) + " of " + std::to_string(all) + " images are done.";
    question_ = Question{"Images are being made", text + " Stop now?", "Stop", "Go on", std::move(action)};
}

void App::update_title() {
    const std::string title = (path_.empty() ? "untitled" : to_utf8(path_.filename())) + (editor_.modified() ? " (edited)" : "") + " - Voxeler";
    if (title == title_) return;
    title_ = title;
    host_.set_title(title);
}

std::optional<Box> App::scene_box() const {
    const Document& doc = editor_.document();
    std::optional<Box> all;
    for (const Instance& i : flatten(doc, editor_.frame())) all = joined(all, instance_bounds(doc, i));
    return all;
}

void App::frame_view() {
    if (const auto all = scene_box()) camera_ = framed(camera_, to_float(all->lo), to_float(all->hi));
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

bool App::frame(const gpu::TexturePtr& backbuffer, const platform::FrameInfo& window) {
    // Laid out as in a smaller window with larger pixels, so that everything grows alike and stays sharp.
    const platform::FrameInfo info{window.width / interface_size_, window.height / interface_size_, window.scale * interface_size_, window.seconds, window.gpu_time};
    playing_ = playing_ && editor_.mode == Mode::Sculpt && last_frame(editor_.document()) > 0;
    // A change belongs to the frame it was started in.
    if (playing_ && !editor_.editing()) {
        play_time_ += info.seconds * static_cast<double>(frames_per_second_);
        editor_.set_frame(static_cast<int>(play_time_) % (last_frame(editor_.document()) + 1));
    }
    turn_view(info.seconds);
    if (exporting_) exporting_->spent += info.seconds;
    take_dropped();
    live_.begin_frame(info.seconds, info.gpu_time);
    ui_.begin_frame(info);
    guarded([&] { update_download(); });
    guarded_ui([&] { menu_bar(); });
    const FreeSpace free = dock_space(editor_.mode);
    const auto panel = [&](const char* name, void (App::*content)()) {
        if (hidden_panels_.contains(name)) return;
        if (ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoFocusOnAppearing)) guarded_ui([&] { (this->*content)(); });
        ImGui::End();
    };
    if (editor_.mode == Mode::Render) {
        panel(panels::kRender, &App::render_inspector);
    } else {
        panel(panels::kTools, &App::sculpt_tools);
        panel(panels::kProperties, &App::properties_panel);
        panel(panels::kObjects, &App::objects_panel);
        panel(panels::kColor, &App::color_panel);
        place_new_beside(panels::kColor);
        panel(panels::kAnimation, &App::animation_panel);
        if (color_first_ && bring_before(panels::kColor, panels::kAnimation)) color_first_ = false;
    }
    guarded_ui([&] { view_panel(free.origin, free.size, info.scale); });
    if (!ImGui::GetIO().WantTextInput) guarded([&] { shortcuts(); });
    guarded_ui([&] { script_window(); });
    guarded([&] { games_.keep_up(); });
    dialogs();
    const std::string told = error_;
    update_title();
    guarded([&] { draw_view(); });
    guarded([&] { ui_.end_frame(backbuffer); });
    guarded([&] { keep_layout(); });
    guarded([&] { keep_backup(info.seconds); });
    if (const int cursor = ImGui::GetMouseCursor(); cursor != cursor_) {
        cursor_ = cursor;
        host_.set_cursor(cursor_for(cursor));
    }

    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool tooltip_due = g.HoverItemDelayId != 0 && std::min(g.HoverItemDelayTimer, g.MouseStationaryTimer) < 0.2f;
    const bool message_due = !error_.empty() && error_ != told;
    return playing_ || turning_ || (flying_ && drag_ == Drag::Orbit) || refining_ || games_.busy() || tooltip_due || message_due || !g.InputEventsQueue.empty() || failures_ != device_.failures();
}

void App::load_interface_size() {
    const std::string text = host_.load_setting("interface_size");
    if (text.empty()) return;
    const auto size = std::find_if(kInterfaceSizes.begin(), kInterfaceSizes.end(), [&](int percent) { return std::to_string(percent) == text; });
    if (size == kInterfaceSizes.end()) throw InvalidArgument("unknown interface size in the settings: " + text);
    interface_size_ = static_cast<float>(*size) / 100.0f;
}

void App::set_interface_size(int percent) {
    const float size = static_cast<float>(percent) / 100.0f;
    // The pointer stays where it is on the screen.
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(io.MousePos.x * interface_size_ / size, io.MousePos.y * interface_size_ / size);
    interface_size_ = size;
    host_.save_setting("interface_size", std::to_string(percent));
}

void App::keep_hidden_panels() {
    std::string names;
    for (const std::string& name : hidden_panels_) names += name + "\n";
    host_.save_setting("hidden_panels", names);
}

void App::keep_backup(double seconds) {
    if (finished_ || !backup_.is_due(editor_, seconds)) return;
    backup_.write(editor_);
    if (const std::string original = to_utf8(path_); host_.load_setting("backup_of") != original) host_.save_setting("backup_of", original);
}

void App::keep_layout() {
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantSaveIniSettings && !finished_) return;
    io.WantSaveIniSettings = false;
    host_.save_setting("layout", saved_layout());
}

std::vector<App::Placed> App::placed(const Document& doc, std::span<const Instance> instances) {
    std::vector<Placed> out;
    for (const Instance& i : instances)
        if (i.visible) out.push_back({i, doc.models[static_cast<size_t>(i.model)]});
    return out;
}

void App::show_palette(const Palette& palette) {
    if (shown_palette_ == palette) return;
    shown_palette_ = palette;
    renderer_.set_palette(palette);
}

// A failure of the graphics device leaves nothing to rely on there.
void App::send_all_again() {
    failures_ = device_.failures();
    ui_.forget_all();
    games_.forget_picture();
    objects_revision_ = scene_revision_ = -1;
    shown_others_.reset();
    shown_scene_.reset();
    shown_palette_.reset();
    shown_.reset();
    undrawn_.reset();
    scene_ready_ = false;
    live_.forget_shown();
    renderer_.forget_all();
    if (!sky_path_.empty()) renderer_.set_sky_image(read_hdr(sky_path_));
}

void App::draw_view() {
    refining_ = false;
    if (failures_ != device_.failures()) send_all_again();
    if (!view_texture_) return;
    if (exporting_) return continue_export();
    // What failed waits for a change, or its message would come back in every frame.
    const ViewState now{view_texture_.get(), editor_.mode, editor_.revision(), camera_};
    if (undrawn_ == now) return;
    undrawn_ = now;
    if (editor_.mode == Mode::Render) {
        if (scene_revision_ != editor_.revision()) {
            scene_revision_ = editor_.revision();
            sync_scene(editor_.document(), editor_.frame());
        }
        if (!scene_ready_) return;
        draw_render();
    } else {
        draw_sculpt();
    }
    undrawn_.reset();
    drawn_on_ = view_texture_.get();
}

// The edited object has bricks of its own, so a stroke never rebuilds the rest of the scene.
void App::sync_objects() {
    if (objects_revision_ == editor_.revision()) return;
    // Recorded first, so a scene that cannot be shown reports its error once.
    objects_revision_ = editor_.revision();
    const Document& doc = editor_.document();
    show_palette(doc.palette);
    const auto& active = editor_.active();
    placement_ = active ? Placement{instance_bounds(doc, *active), active->transform.rotation} : Placement{};
    renderer_.set_model(active && active->visible ? doc.models[static_cast<size_t>(active->model)] : nullptr, editor_.selection());
    std::vector<Placed> others = placed(doc, editor_.others());
    if (others == shown_others_) return;
    shown_others_ = std::move(others);
    renderer_.set_surroundings(brickmap_of_instances(doc, editor_.others()));
}

void App::draw_sculpt() {
    sync_objects();
    EditViewOptions options = view_options_;
    options.show_walls = editor_.walls && editor_.active_node() >= 0;
    options.show_ground = editor_.ground;
    options.plane = editor_.plane;
    // Objects under edit stand out. While arranging, all count the same.
    options.fade_surroundings = arranging() ? 0.0f : 0.4f;
    const SculptShot shot{view_texture_.get(), editor_.revision(), camera_, options};
    if (shown_ == shot) return;
    shown_ = shot;
    live_.forget_shown();
    renderer_.draw_edit_view(view_texture_, camera_, placement_, options);
}

void App::sync_scene(const Document& doc, int frame) {
    show_palette(doc.palette);
    const std::vector<Instance> instances = flatten(doc, frame);
    TracedScene now{placed(doc, instances), doc.materials};
    if (now == shown_scene_) return;
    const bool same_voxels = scene_ready_ && shown_scene_ && shown_scene_->objects == now.objects;
    shown_scene_ = std::move(now);
    if (same_voxels && renderer_.set_materials(*doc.materials)) return;
    scene_ready_ = false;
    renderer_.set_scene(brickmap_of_instances(doc, instances), *doc.materials);
    scene_ready_ = true;
}

void App::draw_render() {
    shown_.reset();
    const RenderSettings settings = render_settings_from(editor_.document().render_objects);
    Camera camera = picture_camera();
    camera.yaw += kTurn * static_cast<float>(turned_);
    if (made_ && renderer_.still_shows(*made_, camera, settings)) return live_.show_finished(view_texture_, *made_, settings, denoise_);
    made_.reset();
    const Vec3i size{std::max(1, static_cast<int>(view_size_.x)), std::max(1, static_cast<int>(view_size_.y)), 1};
    refining_ = live_.show(view_texture_, size, camera, settings, max_samples_, denoise_);
}

void App::continue_export() {
    try {
        shown_.reset();
        sync_scene(exporting_->doc, exporting_->shots[exporting_->done].frame);
        if (exporting_->engine ? render_shot() : trace_shot()) finish_shot();
        // The news of another program bring the next frame.
        refining_ = !offline_;
    } catch (const std::exception&) {
        stop_export();
        throw;
    }
}

bool App::trace_shot() {
    ImageExport& job = *exporting_;
    if (job.picture.size() != Vec3i{job.width, job.height, 1}) job.picture = renderer_.create_picture(job.width, job.height);
    live_.advance(view_texture_, job.picture, job.shots[job.done].camera, job.settings, job.samples, job.denoise);
    return job.picture.samples() >= job.samples;
}

bool App::render_shot() {
    ImageExport& job = *exporting_;
    const auto& [camera, frame] = job.shots[job.done];
    if (!offline_) {
        renderer_files_.clear();
        const auto& renderers = files_of(*job.engine).folder;
        if (!renderers) throw ProgramError(std::string(job.engine->name) + " is not on this computer yet. Download it under Renderer first.");
        const std::optional<SkyImage> sky = job.settings.sky == SkyKind::Image && !sky_path_.empty() ? std::optional(read_hdr(sky_path_)) : std::nullopt;
        const OfflineScene scene = offline_scene(job.doc, frame, {camera, job.width, job.height, job.samples, job.denoise}, job.settings, sky);
        offline_.emplace(host_, job.engine->name, [&](const std::filesystem::path& folder) { return write_job(*job.engine, scene, folder, *renderers); });
    }
    if (!offline_->update()) return false;
    const LightImage light = read_light(offline_->folder(), job.width, job.height);
    offline_.reset();
    job.picture = renderer_.picture_of(before_backdrop(light, job.settings), camera, job.settings);
    return true;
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
    if (std::exchange(scene_box_for_, editor_.revision()) != editor_.revision()) scene_box_ = scene_box();
    view_ = camera_frame(camera_, size.x / size.y, scene_box_ ? reach_of(camera_, to_float(scene_box_->lo), to_float(scene_box_->hi)) : 0.0f);

    ImGui::SetNextWindowPos(view_origin_);
    ImGui::SetNextWindowSize(view_size_);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    if (ImGui::Begin("view", nullptr, kView)) {
        // A new texture holds anything until it is drawn on.
        if (!undrawn_ || drawn_on_ == view_texture_.get()) ImGui::GetWindowDrawList()->AddImage(ui_.show(view_texture_), view_origin_, {origin.x + size.x, origin.y + size.y});
        ImGui::InvisibleButton("surface", view_size_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        const bool hovered = ImGui::IsItemHovered();
        view_input(!use_cube(hovered) && hovered);
        view_overlay();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

std::array<App::Arrow, 3> App::arrows_on(const Box& bounds) const {
    const Vec3f center = to_float(bounds.lo + bounds.hi) * 0.5f;
    const float reach = (view_.orthographic ? length(view_.up) : length(view_.eye - center) * length(view_.up)) * 0.28f;
    std::array<Arrow, 3> out;
    const ScreenPoint from = project(view_, center);
    for (int a = 0; a < 3; ++a) {
        const ScreenPoint to = project(view_, center + to_float(unit_axis(a)) * reach);
        Arrow& arrow = out[static_cast<size_t>(a)];
        arrow = {to_screen(from), to_screen(to)};
        // One pointing at the viewer has no direction to show.
        arrow.shown = from.in_front && to.in_front && std::hypot(arrow.to.x - arrow.from.x, arrow.to.y - arrow.from.y) >= 4.0f;
    }
    return out;
}

int App::hovered_axis(const std::array<Arrow, 3>& arrows) const {
    const ImVec2 m = ImGui::GetIO().MousePos;
    int best = -1;
    float nearest = 9.0f;
    for (int a = 0; a < 3; ++a) {
        const Arrow& arrow = arrows[static_cast<size_t>(a)];
        if (!arrow.shown) continue;
        const float dx = arrow.to.x - arrow.from.x, dy = arrow.to.y - arrow.from.y;
        const float t = std::clamp(((m.x - arrow.from.x) * dx + (m.y - arrow.from.y) * dy) / (dx * dx + dy * dy), 0.25f, 1.15f);
        const float distance = std::hypot(m.x - arrow.from.x - dx * t, m.y - arrow.from.y - dy * t);
        if (distance < nearest) nearest = distance, best = a;
    }
    return best;
}

void App::set_mode(Mode mode) {
    if (mode == editor_.mode) return;
    cancel_drag();
    const auto change = [this, mode] {
        stop_export();
        editor_.mode = mode;
    };
    // What has only just begun is soon made again.
    constexpr double kWorthAsking = 5.0;
    if (exporting_ && (exporting_->done > 0 || exporting_->spent > kWorthAsking)) confirm_stop(change);
    else change();
}

Camera App::picture_camera() const {
    Camera camera = camera_;
    camera.field_of_view = render_settings_from(editor_.document().render_objects).field_of_view;
    return camera;
}

void App::turn_view(double seconds) {
    turning_ = turning_ && editor_.mode == Mode::Render && output_ == Output::Turntable && !exporting_;
    turned_ = turning_ ? std::fmod(turned_ + seconds / turntable_seconds(), 1.0) : 0.0;
}

Document App::document_with(const RenderSettings& s) const {
    Document doc = editor_.document();
    doc.render_objects = with_render_settings(doc.render_objects, s);
    return doc;
}

void App::drag_sun(float dx, float dy) {
    constexpr float kDegreesPerUnit = 0.35f;
    RenderSettings s = render_settings_from(editor_.document().render_objects);
    s.sun_azimuth = std::fmod(s.sun_azimuth + dx * kDegreesPerUnit + 360.0f, 360.0f);
    s.sun_elevation = std::clamp(s.sun_elevation - dy * kDegreesPerUnit, kLowestSun, 90.0f);
    editor_.set_draft(document_with(s));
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
    combine_ = io.KeyShift ? Combine::Add : (io.KeyAlt || io.KeyCtrl ? Combine::Subtract : Combine::Replace);
    if (editor_.mode == Mode::Render) {
        drag_ = moving_sun_ && !exporting_ ? Drag::Sun : Drag::Orbit;
    } else if (tool == Tool::Object) {
        press_object(ray);
    } else if (tool == Tool::PickColor || (io.KeyAlt && !selects)) {
        if (const auto color = editor_.color_at(ray)) editor_.brush.color = *color;
    } else if (tool == Tool::SelectArea) {
        drag_ = Drag::Marquee;
    } else if (const auto other = editor_.hover(ray).other) {
        editor_.select_node(*other, false);
    } else if (selects) {
        if (editor_.active_node() < 0) return;
        const VoxelModel& model = editor_.model();
        const auto hit = raycast(model, model_ray(*editor_.active(), model.size(), ray));
        if (!hit) editor_.clear_selection();
        else editor_.select(tool == Tool::SelectRegion ? region_marks(model, hit->cell) : color_marks(model, model.at(hit->cell)), combine_);
    } else {
        editor_.begin_stroke(ray);
        if (editor_.stroking()) drag_ = Drag::Tool;
    }
}

void App::press_object(const Ray& ray) {
    const ImGuiIO& io = ImGui::GetIO();
    const auto bounds = selected_bounds();
    dragged_by_ = {};
    drag_axis_ = bounds ? hovered_axis(arrows_on(*bounds)) : -1;
    if (drag_axis_ >= 0) {
        drag_anchor_ = to_float(bounds->lo + bounds->hi) * 0.5f;
        drag_offset_ = distance_along_axis(drag_anchor_, to_float(unit_axis(drag_axis_)), ray);
        drag_ = Drag::NodesOnAxis;
        return;
    }
    const auto hit = editor_.pick(ray);
    if (!hit) {
        drag_ = Drag::Marquee;
        return;
    }
    const int leaf = hit->instance.node, node = io.KeyAlt || io.KeyCtrl ? leaf : top_level_node(editor_.document(), leaf);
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

    if (hovered) scroll(ray);
    if (const float pinch = std::exchange(pinch_, 1.0f); hovered && pinch != 1.0f) zoom(ray, 1.0f / pinch);

    if (hovered && drag_ == Drag::None) {
        drag_ = camera_drag();
        if (drag_ == Drag::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) press_left(ray);
        if (drag_ == Drag::Orbit || drag_ == Drag::Pan || drag_ == Drag::Zoom) grip(ray);
        drag_start_ = last_pointer_ = io.MousePos;
    }

    const float dx = io.MousePos.x - last_pointer_.x, dy = io.MousePos.y - last_pointer_.y;
    const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    switch (drag_) {
        case Drag::None: break;
        case Drag::Orbit:
            fly();
            orbit(dx, dy);
            break;
        case Drag::Pan: pan(dx, dy); break;
        case Drag::Zoom: drag_zoom(dx, dy); break;
        case Drag::Tool: {
            if (dx == 0.0f && dy == 0.0f) break;
            // Fast drags skip pixels between frames, so walk the path.
            const int steps = std::max(1, static_cast<int>(std::hypot(dx, dy) / 4.0f));
            std::vector<Ray> path;
            for (int i = 1; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                const ImVec2 p = to_view({last_pointer_.x + dx * t, last_pointer_.y + dy * t});
                path.push_back(camera_ray(view_, p.x, p.y));
            }
            editor_.continue_stroke(path);
            break;
        }
        case Drag::Marquee: break;
        case Drag::Sun:
            if (dx != 0.0f || dy != 0.0f) drag_sun(dx, dy);
            break;
        case Drag::NodesOnAxis: {
            const Vec3i axis = unit_axis(drag_axis_);
            const float moved = distance_along_axis(drag_anchor_, to_float(axis), ray) - drag_offset_;
            drag_nodes(axis * static_cast<int>(std::lround(moved)));
            break;
        }
        case Drag::NodesOnGround: {
            const bool dragged = std::hypot(io.MousePos.x - drag_start_.x, io.MousePos.y - drag_start_.y) > 4.0f;
            if (dragged && std::abs(ray.direction.z) > 1e-3f) {
                const float t = (drag_anchor_.z - ray.origin.z) / ray.direction.z;
                const Vec3f moved = ray.origin + ray.direction * t - drag_anchor_;
                if (t > 0.0f) drag_nodes({static_cast<int>(std::lround(moved.x)), static_cast<int>(std::lround(moved.y)), 0});
            }
            break;
        }
    }
    last_pointer_ = io.MousePos;

    if (drag_ != Drag::None && !held) {
        if (drag_ == Drag::Tool) editor_.end_stroke();
        if (drag_ == Drag::NodesOnAxis || drag_ == Drag::NodesOnGround || drag_ == Drag::Sun) editor_.commit_draft();
        if (drag_ == Drag::Marquee && editor_.active_node() >= 0) {
            const ImVec2 a = to_view(drag_start_);
            if (arranging()) editor_.select_nodes_in(view_, {a.x, a.y, at.x, at.y}, combine_);
            else editor_.select_area(view_, {a.x, a.y, at.x, at.y}, combine_);
        }
        drag_ = Drag::None;
    }
}

// Changes the scene for every cell, not for every frame.
void App::drag_nodes(Vec3i delta) {
    if (delta == dragged_by_) return;
    dragged_by_ = delta;
    editor_.draft_move_nodes(delta);
}

void App::outline_box(Vec3f low, Vec3f high, unsigned color, float thickness) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    std::array<ScreenPoint, 8> p;
    for (size_t i = 0; i < 8; ++i) p[i] = project(view_, {i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z});
    for (size_t i = 0; i < 8; ++i)
        for (const size_t bit : {size_t{1}, size_t{2}, size_t{4}})
            if (!(i & bit) && p[i].in_front && p[i | bit].in_front) draw->AddLine(to_screen(p[i]), to_screen(p[i | bit]), color, thickness);
}

const std::optional<Box>& App::selection_box() {
    if (selection_box_for_ != editor_.revision()) {
        selection_box_ = editor_.selection_box();
        selection_box_for_ = editor_.revision();
    }
    return selection_box_;
}

const std::optional<Box>& App::selected_bounds() {
    if (selected_bounds_for_ != editor_.revision()) {
        selected_bounds_ = editor_.selected_bounds();
        selected_bounds_for_ = editor_.revision();
    }
    return selected_bounds_;
}

void App::view_overlay() {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const auto note = [&](const std::string& text) {
        const ImVec2 at{view_origin_.x + 12.0f, view_origin_.y + 10.0f};
        draw->AddText({at.x + 1.0f, at.y + 1.0f}, IM_COL32(0, 0, 0, 160), text.c_str());
        draw->AddText(at, IM_COL32(235, 238, 244, 220), text.c_str());
    };
    if (editor_.mode == Mode::Render) {
        if (made_ && !exporting_) return note("Finished picture. It goes away when the view or the scene change");
        if (offline_) {
            const OfflineProgress& p = offline_->progress();
            return note(std::string(exporting_->engine->name) + "  " + (p.status.empty() ? std::to_string(static_cast<int>(p.done * 100.0f)) + "%" : p.status));
        }
        note(std::to_string(render_samples()) + " / " + std::to_string(exporting_ ? exporting_->samples : max_samples_) + (exporting_ ? "  saving image " + std::to_string(exporting_->done + 1) + " of " + std::to_string(exporting_->shots.size()) : ""));
        return;
    }
    draw_cube();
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
        draw->AddText({view_origin_.x + 12.0f, view_origin_.y + 28.0f}, IM_COL32(170, 176, 188, 220), "Drag an object or an arrow, or drag around objects to select them");
    }
    if (drag_ == Drag::Marquee) {
        // Dear ImGui draws nothing when the corners are the wrong way round.
        const ImVec2 low = ImMin(drag_start_, mouse), high = ImMax(drag_start_, mouse);
        draw->AddRectFilled(low, high, IM_COL32(255, 176, 48, 44));
        draw->AddRect(low, high, kShadowLine, 0.0f, 5.0f);
        draw->AddRect(low, high, kSelectionLine, 0.0f, 2.5f);
    } else if (!arranging() && drag_ == Drag::None && !cube_face_ && ImGui::IsItemHovered()) {
        const ImVec2 at = to_view(mouse);
        brush_overlay(camera_ray(view_, at.x, at.y));
    }
}

void App::brush_overlay(const Ray& ray) {
    const Editor::Hover hover = editor_.hover(ray);
    if (hover.other) {
        if (const auto b = node_bounds(editor_.document(), *hover.other, editor_.frame())) outline_box(to_float(b->lo), to_float(b->hi), IM_COL32(235, 238, 244, 170), 1.4f);
        return;
    }
    for (const Box& b : hover.boxes) outline_box(to_float(b.lo), to_float(b.hi), kCursor, 1.6f);
    const int axis = hover.side.x != 0 ? 0 : (hover.side.y != 0 ? 1 : 2);
    const Vec3i u = unit_axis((axis + 1) % 3), v = unit_axis((axis + 2) % 3);
    for (const Box& b : hover.drawing) {
        const Vec3i size = b.size(), corner = b.lo + max(hover.side, Vec3i{}) * size;
        std::array<ImVec2, 4> p;
        bool in_front = true;
        for (size_t i = 0; const Vec3i q : {corner, corner + u * size, corner + (u + v) * size, corner + v * size}) {
            const ScreenPoint s = project(view_, to_float(q));
            in_front = in_front && s.in_front;
            p[i++] = to_screen(s);
        }
        if (in_front) ImGui::GetWindowDrawList()->AddQuadFilled(p[0], p[1], p[2], p[3], IM_COL32(255, 225, 165, 120));
    }
}

void App::object_overlay() {
    const auto& bounds = selected_bounds();
    if (!bounds) return;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    outline_box(to_float(bounds->lo), to_float(bounds->hi), kAccentLine, 1.6f);
    const std::array<Arrow, 3> arrows = arrows_on(*bounds);
    const int active = drag_ == Drag::NodesOnAxis ? drag_axis_ : (drag_ == Drag::None ? hovered_axis(arrows) : -1);
    for (int a = 0; a < 3; ++a) {
        const auto& [from, to, shown] = arrows[static_cast<size_t>(a)];
        if (!shown) continue;
        const unsigned color = a == active ? IM_COL32(255, 235, 170, 255) : kAxes[static_cast<size_t>(a)].color;
        const float x = to.x - from.x, y = to.y - from.y, seen = std::hypot(x, y);
        const ImVec2 along{x / seen, y / seen};
        draw->AddLine(from, to, color, 4.0f);
        draw->AddTriangleFilled({to.x + along.x * 15.0f, to.y + along.y * 15.0f}, {to.x - along.y * 8.0f, to.y + along.x * 8.0f}, {to.x + along.y * 8.0f, to.y - along.x * 8.0f}, color);
    }
}

}  // namespace vxl
