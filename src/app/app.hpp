#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>

#include "core/import.hpp"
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
    bool exporting() const { return exporting_.has_value(); }
    ImVec2 view_origin() const { return view_origin_; }
    ImVec2 view_size() const { return view_size_; }

private:
    enum class Drag { None, Tool, Marquee, Orbit, Pan, NodesOnGround, NodesOnAxis };
    struct Shot {
        Camera camera;
        int frame = 0;
    };
    struct ImageExport {
        std::filesystem::path path;  // a folder when several files are written
        int width = 0, height = 0, samples = 0;
        std::vector<Shot> shots;
        int columns = 0;  // shots per row when they share one image
        bool transparent = false;
        size_t done = 0;
        int frame_before = 0;
        Image sheet{};
    };

    static Document fresh_document();

    // Panels
    void menu_bar();
    void sculpt_tools();
    void choose_tool(Tool tool);
    void toggle_moving();
    void choose_action(Action action);
    void stamp_controls();
    void flat_stamp_controls();
    void solid_stamp_controls();
    void script_controls();
    void script_window();
    void color_panel();
    void color_picker(float width);
    void color_details();
    void edit_color(const ImVec4& rgb);
    void palette_panel();
    void swatch_menu();
    void objects_panel();
    void properties_panel();
    void object_actions();
    void new_object();
    void object_row(int node);
    void object_controls();
    void voxel_controls();
    void arrange_controls();
    void layer_controls();
    void key_controls();
    const std::string& label_of(int node);
    void timeline();
    void render_inspector();
    void camera_controls();
    void image_controls();
    void import_dialog();
    void dialogs();
    void shortcuts();
    void sculpt_shortcuts();

    // View
    void view_panel(ImVec2 origin, ImVec2 size, float scale);
    void view_input(bool hovered);
    void press_left(const Ray& ray);
    void press_object(const Ray& ray);
    void view_overlay();
    void object_overlay();
    void brush_overlay(const Ray& ray);
    void outline_box(Vec3f low, Vec3f high, unsigned color, float thickness);
    const std::optional<WorldBounds>& selection_box();
    int hovered_axis() const;
    void draw_view();
    void sync_scene();
    void sync_whole_scene();
    void sync_sculpt();
    void cancel_drag();
    void sync_render();
    bool arranging() const { return editor_.mode == Mode::Sculpt && editor_.brush.tool == Tool::Object; }
    ImVec2 to_view(ImVec2 screen) const;
    ImVec2 to_screen(const ScreenPoint& p) const;
    void frame_view();
    void frame_object();
    std::optional<Camera> stored_view(int slot) const;
    void store_view(int slot);
    void recall_view(int slot);
    void toggle_projection();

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
    void load_file(const std::filesystem::path& path);
    void load_dialog(const platform::FileType& type);
    void import_voxels(std::span<const ColoredVoxel> voxels, const std::filesystem::path& path);
    void import_points(const std::filesystem::path& path);
    void add_vox_dialog();
    void open_pattern(const std::filesystem::path& path);
    void open_palette(const platform::FileType& type);
    void apply_palette(const Palette& palette);
    void use_picture_palette(const Image& picture);
    void save_palette(const std::string& extension);
    void export_mesh(const std::string& extension);
    void export_layers();
    void use_script(const std::string& name, const std::string& source);
    void compile_current_script();
    void save_script();
    std::optional<std::filesystem::path> choose_target(const platform::FileType& type, const std::string& fallback_stem);

    // Rendering to files
    void export_image();
    void export_turntable();
    void export_animation();
    void export_sprites();
    void start_export(ImageExport job);
    void finish_shot();
    void stop_export();
    void update_title();
    void keep_layout();

    gpu::Device& device_;
    platform::Host& host_;
    UiBackend ui_;
    Renderer renderer_;
    Editor editor_;
    std::filesystem::path path_;
    std::string title_;
    int cursor_ = 0;
    bool finished_ = false;
    std::string error_;
    std::function<void()> pending_;

    Camera camera_;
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
    // What the GPU holds, to skip work when nothing visible changed.
    struct Placed {
        Instance instance;
        ModelPtr model;
        friend bool operator==(const Placed&, const Placed&) = default;
    };
    std::vector<Placed> shown_, shown_others_;
    bool shown_marked_ = false;
    std::vector<Placed> placed(std::span<const Instance> instances) const;
    Vec3i box_low_{}, box_high_{};
    std::optional<WorldBounds> selection_box_;
    int selection_box_for_ = -1;

    Camera rendered_camera_;
    RenderSettings rendered_settings_;
    int max_samples_ = 512;
    bool denoise_ = true;
    int image_width_ = 1920, image_height_ = 1080;
    std::optional<ImageExport> exporting_;
    int samples_per_frame_ = 1;
    int turntable_frames_ = 60;
    int sprite_size_ = 64, sprite_directions_ = 4;

    std::string script_name_, script_source_, script_error_;
    bool script_open_ = false;
    int script_frames_ = 8;
    std::array<int, 3> repeat_{2, 1, 1};
    std::optional<std::filesystem::path> importing_;
    int cloud_size_ = 0, relief_height_ = 32;
    uint8_t swatch_ = 1;  // color under the palette menu

    bool playing_ = false;
    double play_time_ = 0.0;
    float frames_per_second_ = 8.0f;
    bool animation_open_ = false;
    Tool last_brush_ = Tool::Pen;
    uint8_t drawing_value_ = 1;  // what the current drag draws on the flat stamp
    std::map<int, std::string> labels_;
    int labels_revision_ = -1;
    std::array<int, 3> resize_{32, 32, 32};
    int resize_for_ = -1;
};

}  // namespace vxl
