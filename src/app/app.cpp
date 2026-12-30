#include "app.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

#include <imgui_internal.h>

#include "core/mesh.hpp"
#include "core/paths.hpp"
#include "core/vox_io.hpp"
#include "render/image_io.hpp"

namespace vxl {
namespace {

constexpr float kLeftWidth = 188.0f, kRightWidth = 272.0f, kPaletteHeight = 168.0f, kTimelineHeight = 64.0f;
constexpr ImGuiWindowFlags kPanel = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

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
}

Document fresh_document() {
    Document d = new_document({32, 32, 32});
    d.render_objects = with_render_settings({}, {});
    return d;
}

}  // namespace

App::App(gpu::Device& device, platform::Host& host)
    : device_(device), host_(host), ui_(device, host), renderer_(device, gpu::Format::RGBA8), editor_(fresh_document()) {
    apply_theme();
    editor_.brush.color = 82;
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
        if (path.extension() == ".hdr") guarded([&] { use_sky_image(path); });
        else confirm_discard([this, path] { open(path); });
    }
    if (std::holds_alternative<platform::QuitRequest>(event)) confirm_discard([this] { finished_ = true; });
}

void App::confirm_discard(std::function<void()> action) {
    if (editor_.modified()) pending_ = std::move(action);
    else action();
}

void App::use_sky_image(const std::filesystem::path& path) {
    renderer_.set_sky_image(read_hdr(path));
    Document doc = editor_.document();
    RenderSettings settings = render_settings_from(doc.render_objects);
    settings.sky = SkyKind::Image;
    doc.render_objects = with_render_settings(doc.render_objects, settings);
    editor_.apply(std::move(doc));
}

void App::new_scene() {
    confirm_discard([this] {
        editor_.load(fresh_document());
        path_.clear();
        frame_view();
    });
}

void App::open(const std::filesystem::path& path) {
    guarded([&] {
        editor_.load(read_vox(read_file(path)));
        path_ = path;
        frame_view();
    });
}

void App::open_dialog() {
    guarded([&] {
        if (const auto path = host_.choose_open({"Voxel model", "vox"})) confirm_discard([this, path] { open(*path); });
    });
}

void App::write_document(const std::filesystem::path& path) {
    write_file(path, write_vox(editor_.document()));
    editor_.mark_saved();
    path_ = path;
}

bool App::save() {
    if (path_.empty()) return save_as();
    guarded([&] { write_document(path_); });
    return !editor_.modified();
}

bool App::save_as() {
    guarded([&] {
        if (const auto path = host_.choose_save({"Voxel model", "vox"}, path_.empty() ? "untitled.vox" : to_utf8(path_.filename()))) write_document(*path);
    });
    return !editor_.modified();
}

void App::export_obj() {
    guarded([&] {
        const auto path = host_.choose_save({"Wavefront model", "obj"}, path_.empty() ? "untitled.obj" : to_utf8(path_.stem()) + ".obj");
        if (!path) return;
        std::filesystem::path material = *path, image = *path;
        material.replace_extension(".mtl");
        image.replace_extension(".png");
        const auto write_text = [](const std::filesystem::path& to, const std::string& text) { write_file(to, std::as_bytes(std::span(text))); };
        Palette opaque = editor_.document().palette;
        for (Rgba& c : opaque) c.a = 255;
        write_text(*path, obj_text(scene_mesh(editor_.document(), editor_.frame()), to_utf8(material.filename())));
        write_text(material, mtl_text(to_utf8(image.filename())));
        write_file(image, png_bytes(256, 1, std::as_bytes(std::span(opaque))));
    });
}

void App::export_ply() {
    guarded([&] {
        const auto path = host_.choose_save({"PLY model", "ply"}, path_.empty() ? "untitled.ply" : to_utf8(path_.stem()) + ".ply");
        if (!path) return;
        const std::string text = ply_text(scene_mesh(editor_.document(), editor_.frame()), editor_.document().palette);
        write_file(*path, std::as_bytes(std::span(text)));
    });
}

void App::update_title() {
    const std::string title = (path_.empty() ? "untitled" : to_utf8(path_.filename())) + (editor_.modified() ? " (edited)" : "") + " - Voxeler";
    if (title == title_) return;
    title_ = title;
    host_.set_title(title);
}

void App::frame_view() {
    if (editor_.active_node() >= 0) {
        const Vec3f size = to_float(editor_.model().size());
        sculpt_camera_ = framed(sculpt_camera_, {}, size);
    }
    const BrickMap map = brickmap_of_scene(editor_.document(), editor_.frame(), {});
    stage_camera_ = framed(stage_camera_, to_float(map.origin), to_float(map.origin + map.bricks * kBrickSize));
}

bool App::frame(const gpu::TexturePtr& backbuffer, const platform::FrameInfo& info) {
    if (playing_) {
        play_time_ += info.seconds * static_cast<double>(frames_per_second_);
        editor_.set_frame(static_cast<int>(play_time_) % (last_frame(editor_.document()) + 1));
    }
    ui_.begin_frame(info);
    ImGui::GetBackgroundDrawList()->AddRectFilled({0.0f, 0.0f}, {info.width, info.height}, IM_COL32(28, 30, 35, 255));
    guarded_ui([&] { menu_bar(); });
    const float top = ImGui::GetFrameHeight();
    const bool rendering = editor_.mode == Mode::Render;
    const float left = rendering ? 0.0f : kLeftWidth;
    const float bottom = editor_.mode == Mode::Sculpt ? kPaletteHeight : (rendering ? 0.0f : kTimelineHeight);
    const auto panel = [&](const char* name, float x, float y, float w, float h, void (App::*content)()) {
        if (w <= 0.0f || h <= 0.0f) return;
        ImGui::SetNextWindowPos({x, y});
        ImGui::SetNextWindowSize({w, h});
        if (ImGui::Begin(name, nullptr, kPanel)) guarded_ui([&] { (this->*content)(); });
        ImGui::End();
    };
    const float middle = info.height - top;
    if (editor_.mode == Mode::Sculpt) {
        panel("tools", 0.0f, top, left, middle, &App::sculpt_tools);
        panel("inspector", info.width - kRightWidth, top, kRightWidth, middle, &App::sculpt_inspector);
        panel("palette", left, info.height - bottom, info.width - left - kRightWidth, bottom, &App::palette_strip);
    } else if (editor_.mode == Mode::Stage) {
        panel("outline", 0.0f, top, left, middle, &App::stage_outline);
        panel("inspector", info.width - kRightWidth, top, kRightWidth, middle, &App::stage_inspector);
        panel("timeline", left, info.height - bottom, info.width - left - kRightWidth, bottom, &App::timeline);
    } else {
        panel("inspector", info.width - kRightWidth, top, kRightWidth, middle, &App::render_inspector);
    }
    guarded_ui([&] { view_panel(left, top, info.width - left - kRightWidth, middle - bottom, info.scale); });
    if (!ImGui::GetIO().WantTextInput) guarded([&] { shortcuts(); });
    dialogs();
    update_title();
    guarded([&] { draw_view(); });
    ui_.end_frame(backbuffer);

    const bool sampling = editor_.mode == Mode::Render && (exporting_ || renderer_.samples() < max_samples_);
    return playing_ || sampling || drag_ != Drag::None;
}

void App::sync_scene() {
    if (synced_revision_ == editor_.revision() && synced_mode_ == editor_.mode) return;
    const Document& doc = editor_.document();
    const std::vector<int> leaves = editor_.mode == Mode::Stage ? editor_.highlighted_leaves() : std::vector<int>{};
    const bool same_voxels = editor_.mode != Mode::Sculpt && editor_.mode == synced_mode_ && editor_.frame() == synced_frame_ && leaves == synced_leaves_ &&
                             doc.models == synced_.models && doc.nodes == synced_.nodes && doc.layers == synced_.layers;
    // Recorded first, so a scene that cannot be shown reports its error once.
    synced_revision_ = editor_.revision();
    synced_mode_ = editor_.mode;
    synced_frame_ = editor_.frame();
    synced_leaves_ = leaves;
    synced_ = doc;
    if (!same_voxels) sync_voxels();
    renderer_.set_colors(map_, doc.palette, doc.materials);
}

void App::sync_voxels() {
    if (editor_.mode == Mode::Sculpt) {
        const VoxelModel empty({1, 1, 1});
        const VoxelModel& model = editor_.active_node() >= 0 ? editor_.model() : empty;
        map_ = brickmap_of_model(model, editor_.selection_mask());
        box_low_ = {};
        box_high_ = model.size();
    } else {
        map_ = brickmap_of_scene(synced_, synced_frame_, synced_leaves_);
        box_low_ = map_.origin;
        box_high_ = map_.origin + map_.bricks * kBrickSize;
    }
    renderer_.set_voxels(map_);
}

void App::sync_render() {
    const RenderSettings settings = render_settings_from(editor_.document().render_objects);
    if (camera() != rendered_camera_ || settings != rendered_settings_) renderer_.restart_render();
    rendered_camera_ = camera();
    rendered_settings_ = settings;
    if (exporting_) renderer_.resize_render(exporting_->width, exporting_->height);
    else renderer_.resize_render(std::max(1, static_cast<int>(view_size_.x)), std::max(1, static_cast<int>(view_size_.y)));
    Camera shot = camera();
    shot.field_of_view = settings.field_of_view;
    if (renderer_.samples() < (exporting_ ? exporting_->samples : max_samples_)) renderer_.add_sample(shot, settings);
    renderer_.draw_render(view_texture_, settings, denoise_);
    if (exporting_ && renderer_.samples() >= exporting_->samples) finish_image_export();
}

void App::finish_image_export() {
    const ImageExport job = *std::exchange(exporting_, std::nullopt);
    const auto target = device_.create_texture({{job.width, job.height, 1}, gpu::Format::RGBA8, false, true});
    renderer_.draw_render(target, rendered_settings_, denoise_);
    write_file(job.path, png_bytes(job.width, job.height, device_.read_back(target)));
}

void App::draw_view() {
    if (!view_texture_) return;
    sync_scene();
    if (editor_.mode == Mode::Render) {
        sync_render();
        return;
    }
    EditViewOptions options = view_options_;
    options.show_walls = view_options_.show_walls && (editor_.mode == Mode::Stage || editor_.active_node() >= 0);
    renderer_.draw_edit_view(view_texture_, camera(), box_low_, box_high_, options);
}

ImVec2 App::to_view(ImVec2 p) const { return {(p.x - view_origin_.x) / view_size_.x * 2.0f - 1.0f, 1.0f - (p.y - view_origin_.y) / view_size_.y * 2.0f}; }
ImVec2 App::to_screen(const ScreenPoint& p) const {
    return {view_origin_.x + (p.x + 1.0f) * 0.5f * view_size_.x, view_origin_.y + (1.0f - p.y) * 0.5f * view_size_.y};
}

void App::view_panel(float x, float y, float width, float height, float scale) {
    if (width < 16.0f || height < 16.0f) return;
    view_origin_ = {x, y};
    view_size_ = {width, height};
    const Vec3i pixels{static_cast<int>(width * scale), static_cast<int>(height * scale), 1};
    if (!view_texture_ || view_texture_->desc().size != pixels) view_texture_ = device_.create_texture({pixels, gpu::Format::RGBA8, false, true});
    view_ = camera_frame(camera(), width / height);

    ImGui::SetNextWindowPos(view_origin_);
    ImGui::SetNextWindowSize(view_size_);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    if (ImGui::Begin("view", nullptr, kPanel | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::GetWindowDrawList()->AddImage(ui_.show(view_texture_), view_origin_, {x + width, y + height});
        ImGui::InvisibleButton("surface", view_size_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        view_input(ImGui::IsItemHovered());
        view_overlay();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

int App::hovered_axis() const {
    const auto bounds = editor_.selected_bounds();
    if (editor_.mode != Mode::Stage || !bounds) return -1;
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
        const float t = std::clamp(((m.x - s0.x) * dx + (m.y - s0.y) * dy) / squared, 0.25f, 1.08f);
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

void App::view_input(bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsMousePosValid()) return;
    const ImVec2 at = to_view(io.MousePos);
    const Ray ray = camera_ray(view_, at.x, at.y);
    Camera& cam = camera();

    if (hovered && io.MouseWheel != 0.0f) cam.distance = std::clamp(cam.distance * std::pow(0.9f, io.MouseWheel), 1.0f, 8000.0f);

    if (hovered && drag_ == Drag::None) {
        const bool pan_key = ImGui::IsKeyDown(ImGuiKey_Space);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (pan_key && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) || (io.KeyShift && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
            drag_ = Drag::Pan;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            drag_ = Drag::Orbit;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            combine_ = io.KeyShift ? Combine::Add : (io.KeyAlt ? Combine::Subtract : Combine::Replace);
            if (editor_.mode == Mode::Render) {
                drag_ = Drag::Orbit;
            } else if (editor_.mode == Mode::Stage) {
                const auto bounds = editor_.selected_bounds();
                drag_axis_ = hovered_axis();
                if (drag_axis_ >= 0 && bounds) {
                    drag_anchor_ = to_float(bounds->lo + bounds->hi) * 0.5f;
                    drag_offset_ = distance_along_axis(drag_anchor_, to_float(unit_axis(drag_axis_)), ray);
                    drag_ = Drag::NodesOnAxis;
                } else if (const auto hit = pick_instance(editor_.document(), editor_.frame(), ray)) {
                    const int node = io.KeyAlt ? hit->node : top_level_node(editor_.document(), hit->node);
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        editor_.open_node(hit->node);
                        editor_.mode = Mode::Sculpt;
                        frame_view();
                        return;
                    }
                    const auto& selected = editor_.selected_nodes();
                    if (io.KeyShift || std::find(selected.begin(), selected.end(), node) == selected.end()) editor_.select_node(node, io.KeyShift);
                    drag_anchor_ = ray.origin + ray.direction * hit->distance;
                    drag_ = Drag::NodesOnGround;
                } else if (!io.KeyShift) {
                    editor_.set_selected_nodes({});
                }
            } else if (io.KeyAlt && editor_.brush.tool != Tool::SelectArea && editor_.brush.tool != Tool::SelectRegion && editor_.brush.tool != Tool::SelectColor) {
                if (editor_.active_node() >= 0)
                    if (const auto hit = raycast(editor_.model(), ray)) editor_.brush.color = editor_.model().at(hit->cell);
            } else if (editor_.brush.tool == Tool::SelectArea) {
                drag_ = Drag::Marquee;
            } else if (editor_.brush.tool == Tool::SelectRegion || editor_.brush.tool == Tool::SelectColor) {
                if (editor_.active_node() >= 0) {
                    const auto hit = raycast(editor_.model(), ray);
                    if (!hit) editor_.clear_selection();
                    else editor_.select(editor_.brush.tool == Tool::SelectRegion ? region_cells(editor_.model(), hit->cell) : color_cells(editor_.model(), editor_.model().at(hit->cell)), combine_);
                }
            } else {
                editor_.begin_stroke(ray);
                if (editor_.stroking()) drag_ = Drag::Tool;
            }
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
                    if (editor_.brush.tool == Tool::Pen || i == steps) editor_.continue_stroke(camera_ray(view_, p.x, p.y));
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

void App::view_overlay() {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (editor_.mode == Mode::Sculpt) {
        if (drag_ == Drag::Marquee) {
            const ImVec2 m = ImGui::GetIO().MousePos;
            draw->AddRectFilled(drag_start_, m, IM_COL32(247, 173, 66, 36));
            draw->AddRect(drag_start_, m, IM_COL32(247, 173, 66, 220));
        } else if (drag_ == Drag::None && ImGui::IsItemHovered()) {
            const ImVec2 at = to_view(ImGui::GetIO().MousePos);
            const Cells cells = editor_.hover_cells(camera_ray(view_, at.x, at.y));
            const Vec3f one{1.0f, 1.0f, 1.0f};
            if (!cells.empty() && cells.size() <= 8) {
                for (const Vec3i c : cells) outline_box(to_float(c), to_float(c) + one, IM_COL32(255, 210, 130, 230), 1.6f);
            } else if (!cells.empty()) {
                Vec3i low = cells.front(), high = cells.front();
                for (const Vec3i c : cells) low = min(low, c), high = max(high, c);
                outline_box(to_float(low), to_float(high) + one, IM_COL32(255, 210, 130, 230), 1.6f);
            }
        }
    } else if (editor_.mode == Mode::Stage) {
        const auto bounds = editor_.selected_bounds();
        if (!bounds) return;
        outline_box(to_float(bounds->lo), to_float(bounds->hi), IM_COL32(247, 173, 66, 200), 1.6f);
        const Vec3f center = to_float(bounds->lo + bounds->hi) * 0.5f;
        const float reach = (view_.orthographic ? length(view_.up) : length(view_.eye - center) * length(view_.up)) * 0.28f;
        const int active = drag_ == Drag::NodesOnAxis ? drag_axis_ : (drag_ == Drag::None ? hovered_axis() : -1);
        constexpr std::array<unsigned, 3> colors{IM_COL32(232, 92, 92, 255), IM_COL32(110, 205, 120, 255), IM_COL32(96, 150, 245, 255)};
        for (int a = 0; a < 3; ++a) {
            const ScreenPoint p0 = project(view_, center), p1 = project(view_, center + to_float(unit_axis(a)) * reach);
            if (!p0.in_front || !p1.in_front) continue;
            const unsigned color = a == active ? IM_COL32(255, 235, 170, 255) : colors[static_cast<size_t>(a)];
            draw->AddLine(to_screen(p0), to_screen(p1), color, 3.0f);
            draw->AddCircleFilled(to_screen(p1), 6.0f, color);
        }
    } else if (editor_.mode == Mode::Render) {
        const std::string text = std::to_string(renderer_.samples()) + " / " + std::to_string(exporting_ ? exporting_->samples : max_samples_) + (exporting_ ? "  saving image" : "");
        draw->AddText({view_origin_.x + 12.0f, view_origin_.y + 10.0f}, IM_COL32(235, 238, 244, 220), text.c_str());
    }
}

}  // namespace vxl
