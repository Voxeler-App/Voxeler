#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "editor.hpp"
#include "render/renderer.hpp"
#include "ui_backend.hpp"

namespace vxl {

class App {
public:
    App(gpu::Device& device, platform::Host& host);

    void handle(const platform::Event& event);
    // Draws one frame. True when another is needed without waiting for input.
    bool frame(const gpu::TexturePtr& backbuffer, const platform::FrameInfo& info);
    bool finished() const { return finished_; }
    void open(const std::filesystem::path& path);
    const Editor& editor() const { return editor_; }
    int render_samples() const { return renderer_.samples(); }
    const std::string& error() const { return error_; }

private:
    enum class Drag { None, Tool, Marquee, Orbit, Pan, NodesOnGround, NodesOnAxis };
    struct ImageExport {
        std::filesystem::path path;
        int width = 0, height = 0, samples = 0;
    };

    // Panels
    void menu_bar();
    void sculpt_tools();
    void sculpt_inspector();
    void color_inspector();
    void palette_strip();
    void stage_outline();
    void outline_node(int node);
    void stage_inspector();
    void timeline();
    void render_inspector();
    void dialogs();
    void shortcuts();
    void sculpt_shortcuts();
    void stage_shortcuts();

    // View
    void view_panel(float x, float y, float width, float height, float scale);
    void view_input(bool hovered);
    void view_overlay();
    void outline_box(Vec3f low, Vec3f high, unsigned color, float thickness);
    int hovered_axis() const;
    void draw_view();
    void sync_scene();
    void sync_voxels();
    void cancel_drag();
    void sync_render();
    Camera& camera() { return editor_.mode == Mode::Sculpt ? sculpt_camera_ : stage_camera_; }
    ImVec2 to_view(ImVec2 screen) const;
    ImVec2 to_screen(const ScreenPoint& p) const;
    void frame_view();

    // Files
    void guarded(const std::function<void()>& action);
    // Also closes any UI scope the failed action left open.
    void guarded_ui(const std::function<void()>& action);
    void confirm_discard(std::function<void()> action);
    void use_sky_image(const std::filesystem::path& path);
    void new_scene();
    void open_dialog();
    bool save();
    bool save_as();
    void write_document(const std::filesystem::path& path);
    void export_obj();
    void export_ply();
    void finish_image_export();
    void update_title();

    gpu::Device& device_;
    platform::Host& host_;
    UiBackend ui_;
    Renderer renderer_;
    Editor editor_;
    std::filesystem::path path_;
    std::string title_;
    bool finished_ = false;
    std::string error_;
    std::function<void()> pending_;

    Camera sculpt_camera_, stage_camera_;
    CameraFrame view_;
    ImVec2 view_origin_{}, view_size_{};
    gpu::TexturePtr view_texture_;
    EditViewOptions view_options_;
    Drag drag_ = Drag::None;
    ImVec2 drag_start_{};
    ImVec2 last_pointer_{};
    int drag_axis_ = -1;
    Vec3f drag_anchor_{};
    float drag_offset_ = 0.0f;
    Combine combine_ = Combine::Replace;

    BrickMap map_;
    int synced_revision_ = -1;
    Mode synced_mode_ = Mode::Sculpt;
    int synced_frame_ = 0;
    Document synced_;
    std::vector<int> synced_leaves_;
    Vec3i box_low_{}, box_high_{};

    Camera rendered_camera_;
    RenderSettings rendered_settings_;
    int max_samples_ = 512;
    bool denoise_ = true;
    int image_width_ = 1920, image_height_ = 1080;
    std::optional<ImageExport> exporting_;

    bool playing_ = false;
    double play_time_ = 0.0;
    float frames_per_second_ = 8.0f;
    std::array<int, 3> new_size_{32, 32, 32};
    std::array<int, 3> resize_{32, 32, 32};
    int resize_for_ = -1;
};

}  // namespace vxl
