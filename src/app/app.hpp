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

#include "assistant_dialog.hpp"
#include "backup.hpp"
#include "core/import.hpp"
#include "core/voxelize.hpp"
#include "editor.hpp"
#include "game_window.hpp"
#include "keys_dialog.hpp"
#include "navigation.hpp"
#include "object_list.hpp"
#include "properties_panel.hpp"
#include "render/renderer.hpp"
#include "render_page.hpp"
#include "script_panel.hpp"
#include "shortcuts.hpp"
#include "stamp_panel.hpp"
#include "ui_backend.hpp"

namespace vxl {

inline constexpr std::array kInterfaceSizes{75, 100, 125, 150, 175, 200};  // percent

class App {
public:
    App(gpu::Device& device, platform::Host& host);

    void handle(const platform::Event& event);
    // Draws one frame. True when another is needed without waiting for input.
    bool frame(const gpu::TexturePtr& backbuffer, const platform::FrameInfo& window);
    bool finished() const { return finished_; }
    const Camera& camera() const { return view_.camera; }
    void open(const std::filesystem::path& path);
    // Shows a message about the graphics driver.
    void warn(const std::string& text) { warning_ = text; }
    const Editor& editor() const { return editor_; }
    int render_samples() const { return page_.samples(); }
    const std::string& error() const { return error_; }
    bool exporting() const { return page_.exporting().has_value(); }
    bool preparing_game() const { return games_.busy(); }
    bool downloading() const { return page_.downloading(); }
    ImVec2 view_origin() const { return view_.origin(); }
    ImVec2 view_size() const { return view_.size(); }

private:
    enum class Drag { None, Tool, Marquee, View, NodesOnGround, NodesOnAxis, Sun };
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
    void plane_controls();
    void animation_panel();
    void key_marks(int last) const;
    void render_panel();
    // One dialog at a time, the first that is due. The others wait, and come back after it.
    struct Dialog {
        const char* name;
        void (App::*content)();
    };
    std::optional<Dialog> due_dialog() const;
    void dialogs();
    void error_dialog() { message(error_); }
    void warning_dialog() { message(warning_); }
    static void message(std::string& text);
    void unsaved_dialog();
    void question_dialog();
    void import_dialog();
    void games_dialog();
    void assistant_dialog();
    void shortcuts();
    bool reaches(Reach reach) const;
    void run(Command command);
    void object_keys();
    void keys_dialog();

    // View
    void view_panel(ImVec2 origin, ImVec2 size, float scale);
    void view_input(bool hovered);
    void press_left(const Ray& ray);
    void read_keyboard();
    void drag_view(ViewControl::Motion motion, const Ray& ray);
    void press_object(const Ray& ray);
    void view_overlay(bool on_cube);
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
    void draw_view();
    void draw_sculpt();
    void cancel_drag();
    bool arranging() const { return editor_.mode == Mode::Sculpt && editor_.brush.tool == Tool::Object; }
    void frame_view();
    std::optional<Box> scene_box() const;
    void frame_object();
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
    void new_scene();
    void open_dialog();
    bool save();
    bool save_as();
    // Opens it in the editor, with its sky image if that is still there.
    void show_scene(const std::filesystem::path& path);
    void write_document(const std::filesystem::path& path);
    void load_file(const std::filesystem::path& path);
    void load_dialog(const platform::FileType& type);
    // One after the other. Each waits until the questions about the one before it are answered.
    void take_dropped();
    void import_voxels(std::span<const ColoredVoxel> voxels, const std::filesystem::path& path);
    void import_points(const std::filesystem::path& path);
    void import_mesh(const std::filesystem::path& path);
    void add_document(const Document& doc, const std::filesystem::path& path);
    void add_scene_dialog();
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
    void export_vox();
    void export_gltf();
    void export_slices();
    void export_game(GameWindow::Save format);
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
    KeysDialog keys_dialog_;
    AssistantDialog assistants_;
    bool color_first_ = true;  // before the animation, at the start and when shown again
    int cursor_ = 0;
    bool finished_ = false;
    std::string error_, warning_;
    std::function<void()> pending_;  // once the scene is saved or given up
    struct Question {
        const char* title;
        std::string text;
        const char *yes, *no;
        std::function<void()> action;
    };
    std::optional<Question> question_;

    ViewControl view_;
    std::optional<Box> scene_box_;  // of the revision below
    int scene_box_for_ = -1;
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

    void send_all_again();
    int failures_ = 0;  // of the device, dealt with
    ShownScene scene_{renderer_};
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

    RenderPage page_{{device_, host_, editor_, view_, renderer_, scene_, path_}};
    bool refining_ = false;
    GameWindow games_{device_};
    ObjectList objects_{editor_};
    PropertiesPanel properties_{editor_, objects_, keys_};
    StampPanel stamps_;
    ScriptPanel script_;
    std::set<std::string> hidden_panels_;
    std::optional<std::filesystem::path> importing_;
    ColoredMesh importing_mesh_;
    std::deque<std::filesystem::path> dropped_;
    int cloud_size_ = 0, relief_height_ = 32, mesh_size_ = 128;
    bool mesh_solid_ = true, mesh_y_up_ = true, cloud_y_up_ = false;
    uint8_t swatch_ = 1;  // color under the palette menu

    bool playing_ = false;
    double play_time_ = 0.0;
    Tool last_brush_ = Tool::Voxel;
};

}  // namespace vxl
