#pragma once

#include <filesystem>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

#include "editor.hpp"
#include "image_export.hpp"
#include "live_render.hpp"
#include "navigation.hpp"
#include "renderer_store.hpp"

namespace vxl {

enum class Output { Image, Turntable, Animation, Sprites };
inline constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
inline constexpr float kLowestSun = -10.0f;  // degrees

// The Render page: how pictures look, what to make of them, and the picture in the view.
class RenderPage {
public:
    struct Parts {
        gpu::Device& device;
        platform::Host& host;
        Editor& editor;
        ViewControl& view;
        Renderer& renderer;
        ShownScene& scene;
        const std::filesystem::path& scene_path;  // names the files to save
    };
    explicit RenderPage(Parts parts);

    void begin_frame(double seconds, double gpu_time);
    void update_download() { renderers_.update_download(); }
    // What is in the panel. The size is that of the view.
    void panel(Vec3i view_pixels);
    // Draws the picture as far as it is. True while there is more to do.
    bool draw(const gpu::TexturePtr& target);
    // Something else was drawn to the view.
    void forget_shown() { live_.forget_shown(); }
    // After a failure of the device.
    void send_again();
    // Whether the view shows the turntable.
    bool turning() const { return turning_; }
    // Of the animation, in the view.
    int frame() const;
    std::string status() const;
    int samples() const { return exporting_ ? exporting_->samples() : live_.samples(); }

    const std::optional<ImageExport>& exporting() const { return exporting_; }
    // True when the next frame can go on. Otherwise the news of another program bring it.
    bool continue_export(const gpu::TexturePtr& target);
    void stop_export();

    void use_sky_image(const std::filesystem::path& path);
    // Shows the image that the scene names, also after undo or when another scene was opened.
    void follow_sky() { show_sky(editor_.render_settings()); }
    // Whether a drag in the view moves the sun.
    bool moves_sun() const { return moving_sun_ && !exporting_; }
    void drag_sun(float dx, float dy);

    bool downloading() const { return renderers_.download().has_value(); }
    // The renderer that the user wants to remove, once.
    const OfflineEngine* take_unwanted() { return std::exchange(unwanted_, nullptr); }
    void remove_renderer(const OfflineEngine& engine) { renderers_.remove(engine); }

private:
    void show_sky(const RenderSettings& settings);
    void result_controls(Vec3i view_pixels);
    void renderer_choice();
    void size_controls(Vec3i view_pixels);
    void sprite_controls();
    void turntable_controls();
    void result_actions();
    void result_estimate();
    void look_controls();
    void camera_controls();
    void download_controls();
    void export_progress();

    void export_image();
    void export_turntable();
    void export_animation();
    void export_sprites();
    void render_offline();
    void start_export(ImageOrder order);
    bool turntable_plays() const { return play_in_turntable_ && last_frame(editor_.document()) > 0; }
    // As many as were asked for, or as the animation needs.
    int turntable_shots() const { return turntable_plays() ? in_whole_loops(editor_.document(), turntable_images_, platform::kVideoRate) : turntable_images_; }
    // Of finished pictures.
    Camera picture_camera() const;

    gpu::Device& device_;
    platform::Host& host_;
    Editor& editor_;
    ViewControl& view_;
    Renderer& renderer_;
    ShownScene& scene_;
    const std::filesystem::path& path_;

    LiveRender live_{device_, renderer_};
    int max_samples_ = 256;
    bool denoise_ = true;
    int image_width_ = 1920, image_height_ = 1080;
    RendererStore renderers_{host_};
    std::optional<ImageExport> exporting_;
    const OfflineEngine* engine_ = nullptr;  // none for Voxeler's own
    const OfflineEngine* unwanted_ = nullptr;
    std::optional<Picture> made_;  // by another program, shown until the scene or view change
    std::string shown_sky_;  // or tried to
    Output output_ = Output::Image;
    int turntable_images_ = 4 * platform::kVideoRate;
    enum class TurntableFile { Video, Gif, Images };
    TurntableFile turntable_file_ = TurntableFile::Video;
    bool play_in_turntable_ = true;
    bool turning_ = false;
    double turned_ = 0.0;   // turns
    bool moving_sun_ = false;
    int sprite_size_ = 64, sprite_directions_ = 4;
};

}  // namespace vxl
