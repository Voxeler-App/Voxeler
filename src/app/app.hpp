#pragma once

#include <array>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <variant>

#include "backup.hpp"
#include "core/import.hpp"
#include "editor.hpp"
#include "game_window.hpp"
#include "navigation.hpp"
#include "render/renderer.hpp"
#include "live_render.hpp"
#include "program_run.hpp"
#include "renderer_download.hpp"
#include "shortcuts.hpp"
#include "ui_backend.hpp"

namespace vxl {

enum class Output { Image, Turntable, Animation, Sprites };
inline constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
inline constexpr float kLowestSun = -10.0f;  // degrees
inline constexpr int kVideoRate = 30;        // images per second
inline constexpr std::array kInterfaceSizes{75, 100, 125, 150, 175, 200};  // percent

struct StampFace {
    std::array<ImVec2, 4> corners;
    ImU32 color = 0;
};

class App {
public:
    App(gpu::Device& device, platform::Host& host);

    void handle(const platform::Event& event);
    // Draws one frame. True when another is needed without waiting for input.
    bool frame(const gpu::TexturePtr& backbuffer, const platform::FrameInfo& window);
    bool finished() const { return finished_; }
    const Camera& camera() const { return camera_; }
    void open(const std::filesystem::path& path);
    const Editor& editor() const { return editor_; }
    int render_samples() const { return exporting_ ? exporting_->picture.samples() : live_.samples(); }
    const std::string& error() const { return error_; }
    bool exporting() const { return exporting_.has_value(); }
    bool preparing_game() const { return games_.busy(); }
    bool downloading() const { return download_.has_value(); }
    ImVec2 view_origin() const { return view_origin_; }
    ImVec2 view_size() const { return view_size_; }

private:
    enum class Drag { None, Tool, Marquee, Orbit, Pan, NodesOnGround, NodesOnAxis, Sun, Zoom };
    struct Shot {
        Camera camera;
        int frame = 0;
    };
    struct ImageExport {
        std::filesystem::path path;  // a folder when several files are written, empty to only show the picture
        int width = 0, height = 0, samples = 0;
        std::vector<Shot> shots;
        int columns = 0;  // shots per row when they share one image
        bool transparent = false;
        // As they were at the start, so that work can go on meanwhile.
        Document doc{};
        RenderSettings settings{};
        bool denoise = true;
        size_t done = 0;
        Image sheet{};
        Picture picture{};
        const OfflineEngine* engine = nullptr;  // none for Voxeler's own
        std::unique_ptr<platform::Video> video{};
        double spent = 0.0;  // seconds
    };

    static Document fresh_document();

    // Panels
    void menu_bar();
    void panel_choices();
    void keep_hidden_panels();
    void sculpt_tools();
    void choose_tool(Tool tool);
    void invert_selection();  // of voxels, or of objects while arranging
    void take_brush();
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
    void palette(ImVec2 area);
    void swatch_menu();
    void objects_panel();
    void properties_panel();
    void object_actions();
    void new_object();
    void object_row(int node);
    void tag_row(int node);
    void tag_menu(int node, const std::string& tag);
    void add_tag_menu(int node, float top);
    // The selected objects when this is one of them.
    std::vector<int> meant_with(int node) const;
    bool any_shown(std::span<const int> nodes) const;
    // Hides all of them, or shows them when all are hidden.
    void toggle_shown(std::span<const int> nodes);
    void object_controls();
    void voxel_controls();
    void object_size_controls();
    void edge_controls();
    void combine_controls();
    void align_controls();
    const std::string& label_of(int node);
    void plane_controls();
    void animation_panel();
    void key_marks(int last) const;
    void render_inspector();
    void result_controls();
    void renderer_choice();
    void size_controls();
    void sprite_controls();
    void turntable_controls();
    void result_actions();
    void result_estimate();
    void look_controls();
    RenderSettings render_settings() const { return render_settings_from(editor_.document().render_objects); }
    Document document_with(const RenderSettings& s) const;
    void camera_controls();
    void download_controls();
    void export_progress();
    // One dialog at a time, the first that is due. The others wait, and come back after it.
    struct Dialog {
        const char* name;
        void (App::*content)();
    };
    std::optional<Dialog> due_dialog() const;
    void dialogs();
    void message_dialog();
    void unsaved_dialog();
    void question_dialog();
    void import_dialog();
    void games_dialog();
    void shortcuts();
    bool reaches(Reach reach) const;
    void run(Command command);
    void object_keys();
    void keys_dialog();
    void take_keys();

    // View
    void view_panel(ImVec2 origin, ImVec2 size, float scale);
    void view_input(bool hovered);
    void press_left(const Ray& ray);
    void load_navigation();
    void navigation_menu();
    void read_keyboard();
    // What a click in this frame starts.
    Drag camera_drag() const;
    // What two fingers do that start moving now.
    Drag finger_drag() const;
    void grip(const Ray& ray);
    void orbit(float dx, float dy);
    void pan(float dx, float dy);
    void zoom(const Ray& ray, float factor);
    void scroll(const Ray& ray);
    void drag_zoom(float dx, float dy);
    void fly();
    ImVec2 cube_middle() const;
    // True while the pointer is on it.
    bool use_cube(bool hovered);
    void draw_cube();
    void press_object(const Ray& ray);
    void view_overlay();
    void object_overlay();
    void brush_overlay(const Ray& ray);
    void outline_box(Vec3f low, Vec3f high, unsigned color, float thickness);
    const std::optional<Box>& selection_box();
    const std::optional<Box>& selected_bounds();
    void drag_nodes(Vec3i delta);
    // The handles for moving objects, on screen.
    struct Arrow {
        ImVec2 from, to;
        bool shown = false;
    };
    std::array<Arrow, 3> arrows_on(const Box& bounds) const;
    int hovered_axis(const std::array<Arrow, 3>& arrows) const;
    void set_mode(Mode mode);
    // The camera of finished pictures.
    Camera picture_camera() const;
    void drag_sun(float dx, float dy);
    void turn_view(double seconds);
    void draw_view();
    void draw_sculpt();
    void draw_render();
    void sync_objects();
    void sync_scene(const Document& doc, int frame);
    void continue_export();
    // These return true when the picture is finished.
    bool trace_shot();
    bool render_shot();
    void cancel_drag();
    bool arranging() const { return editor_.mode == Mode::Sculpt && editor_.brush.tool == Tool::Object; }
    ImVec2 to_view(ImVec2 screen) const;
    ImVec2 to_screen(const ScreenPoint& p) const;
    void frame_view();
    std::optional<Box> scene_box() const;
    void frame_object();
    std::optional<Camera> stored_view(int slot) const;
    void store_view(int slot);
    void recall_view(int slot);
    void toggle_projection();

    // Files
    // Several at once are shown together.
    void report(const std::string& problem);
    void guarded(const std::function<void()>& action);
    // Also closes any UI scope the failed action left open.
    void guarded_ui(const std::function<void()>& action);
    void confirm_discard(std::function<void()> action);
    // Asks before an export of files is stopped by the action.
    void confirm_stop(std::function<void()> action);
    // Asks before files are replaced that the save dialog did not name.
    void confirm_replace(std::span<const std::filesystem::path> files, std::function<void()> action);
    void use_sky_image(const std::filesystem::path& path);
    void new_scene();
    void open_dialog();
    bool save();
    bool save_as();
    void write_document(const std::filesystem::path& path);
    void load_file(const std::filesystem::path& path);
    void load_dialog(const platform::FileType& type);
    // One after the other. Each waits until the questions about the one before it are answered.
    void take_dropped();
    void import_voxels(std::span<const ColoredVoxel> voxels, const std::filesystem::path& path);
    void import_points(const std::filesystem::path& path);
    void import_mesh(const std::filesystem::path& path);
    void add_document(const Document& doc, const std::filesystem::path& path);
    void add_vox_dialog();
    void open_pattern(const std::filesystem::path& path);
    void open_palette(const platform::FileType& type);
    void apply_palette(const Palette& palette);
    void use_picture_palette(const Image& picture);
    void save_palette_image();
    void save_palette_text();
    // `text` gets the name of the material file.
    void export_obj(const std::function<std::string(const std::string&)>& text);
    void export_voxel_obj();
    void export_smooth_obj();
    void export_ply();
    void export_gltf();
    void export_slices();
    void export_game(GameWindow::Save format);
    void use_script(const std::string& name, const std::string& source);
    void compile_current_script();
    void save_script();
    std::optional<std::filesystem::path> choose_target(const platform::FileType& type, const std::string& fallback_stem, const std::string& suffix = {});

    // Rendering to files
    void export_image();
    void export_turntable();
    void export_animation();
    void export_sprites();
    void render_offline();
    struct RendererFiles {
        std::optional<std::filesystem::path> folder;  // the one that has everything the renderer needs
        std::vector<RendererPart> missing;            // in the user's own folder
    };
    // Read from disk again only when the list opens, a picture starts, or a download or removal ends.
    const RendererFiles& files_of(const OfflineEngine& engine);
    void stop_download();
    void start_download(const OfflineEngine& engine);
    void update_download();
    void remove_renderer(const OfflineEngine& engine);
    void start_export(ImageExport job);
    void finish_shot();
    std::vector<std::byte> pixels_of(Picture& picture, const RenderSettings& settings, bool denoise);
    void stop_export();
    void update_title();
    void keep_layout();
    void load_interface_size();
    void set_interface_size(int percent);
    void quit();
    void keep_backup(double seconds);
    void recovery_dialog();
    void load_backup(const std::filesystem::path& original);
    void remember_file(const std::filesystem::path& path);
    void keep_recent_files();
    void open_recent(const std::filesystem::path& path);

    gpu::Device& device_;
    platform::Host& host_;
    UiBackend ui_;
    Renderer renderer_;
    Editor editor_;
    std::filesystem::path path_;
    Backup backup_;
    std::vector<std::filesystem::path> recent_;  // the last one first
    std::string title_;
    float interface_size_ = 1.0f;
    Shortcuts keys_;
    bool choosing_keys_ = false;
    std::optional<Command> keys_for_;  // waits for its new keys
    std::string keys_note_;
    Navigation navigation_ = kUsualNavigation;
    Vec3f pivot_{};  // what the view turns around
    Drag scrolling_ = Drag::Orbit;
    double scrolled_at_ = -1.0;
    platform::Wheel::Source scrolled_by_{};
    float pinch_ = 1.0f;
    bool flying_ = false;
    std::array<ImGuiKey, 6> fly_keys_{};  // right, left, ahead, back, up, down
    bool show_cube_ = false;
    std::optional<size_t> cube_face_;  // under the pointer
    bool color_first_ = true;  // before the animation, at the start and when shown again
    int cursor_ = 0;
    bool finished_ = false;
    std::string error_;
    std::function<void()> pending_;  // once the scene is saved or given up
    struct Question {
        const char* title;
        std::string text;
        const char *yes, *no;
        std::function<void()> action;
    };
    std::optional<Question> question_;

    Camera camera_;
    CameraFrame view_;
    std::optional<Box> scene_box_;  // of the revision below
    int scene_box_for_ = -1;
    ImVec2 view_origin_{}, view_size_{};
    gpu::TexturePtr view_texture_;
    EditViewOptions view_options_;
    Drag drag_ = Drag::None;
    ImVec2 drag_start_{};
    ImVec2 last_pointer_{};
    int drag_axis_ = -1;
    Vec3f drag_anchor_{};
    float drag_offset_ = 0.0f;
    Vec3i dragged_by_{};
    Combine combine_ = Combine::Replace;

    // What the GPU holds, to skip work when nothing visible changed.
    struct Placed {
        Instance instance;
        ModelPtr model;
        friend bool operator==(const Placed&, const Placed&) = default;
    };
    struct TracedScene {
        std::vector<Placed> objects;
        std::shared_ptr<const Materials> materials;
        friend bool operator==(const TracedScene& a, const TracedScene& b) { return a.objects == b.objects && (a.materials == b.materials || *a.materials == *b.materials); }
    };
    static std::vector<Placed> placed(const Document& doc, std::span<const Instance> instances);
    void send_all_again();
    int failures_ = 0;  // of the device, dealt with
    void show_palette(const Palette& palette);
    int objects_revision_ = -1, scene_revision_ = -1;
    std::optional<std::vector<Placed>> shown_others_;
    std::optional<TracedScene> shown_scene_;
    bool scene_ready_ = false;  // not when it was too large, for example
    std::optional<Palette> shown_palette_;
    Placement placement_;
    // What the view texture shows.
    struct SculptShot {
        const gpu::Texture* target;
        int revision;
        Camera camera;
        EditViewOptions options;
        friend bool operator==(const SculptShot&, const SculptShot&) = default;
    };
    std::optional<SculptShot> shown_;  // what the view texture holds, unless a render does
    struct ViewState {
        const gpu::Texture* target;
        Mode mode;
        int revision;
        Camera camera;
        friend bool operator==(const ViewState&, const ViewState&) = default;
    };
    std::optional<ViewState> undrawn_;  // what failed
    const gpu::Texture* drawn_on_ = nullptr;
    std::optional<Box> selection_box_, selected_bounds_;
    int selection_box_for_ = -1, selected_bounds_for_ = -1;

    LiveRender live_{device_, renderer_};
    bool refining_ = false;
    int max_samples_ = 256;
    bool denoise_ = true;
    int image_width_ = 1920, image_height_ = 1080;
    std::optional<ImageExport> exporting_;
    const OfflineEngine* engine_ = nullptr;  // none for Voxeler's own
    std::optional<ProgramRun> offline_;     // the shot being exported
    std::optional<Picture> made_;           // by another program, shown until the scene or view change
    std::optional<RendererDownload> download_;
    std::map<const OfflineEngine*, RendererFiles> renderer_files_;
    std::filesystem::path sky_path_;
    GameWindow games_{device_};
    Output output_ = Output::Image;
    int turntable_images_ = 4 * kVideoRate;
    bool turntable_video_ = true;
    double turntable_seconds() const { return static_cast<double>(turntable_images_) / kVideoRate; }
    bool turning_ = false;  // the view shows the turntable
    double turned_ = 0.0;   // turns
    bool moving_sun_ = false;
    int sprite_size_ = 64, sprite_directions_ = 4;

    struct StampPicture {
        ModelPtr pattern;
        Palette palette{};
        float width = 0.0f;
        std::vector<StampFace> faces;
    };
    StampPicture stamp_picture_;
    std::string script_name_, script_source_, script_error_;
    bool script_open_ = false;
    int script_frames_ = 8;
    std::set<std::string> hidden_panels_;
    std::array<int, 3> repeat_{2, 1, 1};
    int reach_ = 1;  // of the edge tools
    std::optional<std::filesystem::path> importing_;
    std::deque<std::filesystem::path> dropped_;
    int cloud_size_ = 0, relief_height_ = 32, mesh_size_ = 128;
    bool mesh_solid_ = true, mesh_y_up_ = true;
    uint8_t swatch_ = 1;  // color under the palette menu

    bool playing_ = false;
    double play_time_ = 0.0;
    float frames_per_second_ = 8.0f;
    Tool last_brush_ = Tool::Pen;
    uint8_t drawing_value_ = 1;  // what the current drag draws on the flat stamp
    std::map<int, std::string> labels_;
    int labels_revision_ = -1;
    std::array<char, 128> tag_name_{};  // being typed
    std::array<int, 3> resize_{32, 32, 32};
    int resize_for_ = -1;
};

}  // namespace vxl
