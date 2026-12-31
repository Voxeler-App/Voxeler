#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include "core/colors.hpp"
#include "live_render.hpp"
#include "program_run.hpp"
#include "renderer_store.hpp"
#include "shown_scene.hpp"

namespace vxl {

struct Shot {
    Camera camera;
    int frame = 0;
};

// The pictures to make, with the scene and settings as they were at the start, so that work can go on meanwhile.
struct ImageOrder {
    std::filesystem::path path;  // a folder when several files are written, empty to only show the picture
    int width = 0, height = 0, samples = 0;
    std::vector<Shot> shots;
    int columns = 0;  // shots per row when they share one image
    bool transparent = false;
    std::unique_ptr<platform::Video> video{};
    Document doc{};
    RenderSettings settings{};
    bool denoise = true;
    const OfflineEngine* engine = nullptr;  // none for Voxeler's own
};

// What a picture looks like when it is saved.
std::vector<std::byte> pixels_of(gpu::Device& device, Renderer& renderer, Picture& picture, const RenderSettings& settings, bool denoise);

// Makes pictures one after the other and writes them. Destroying it stops the work.
class ImageExport {
public:
    struct Tools {
        gpu::Device& device;
        platform::Host& host;
        Renderer& renderer;
        LiveRender& live;
        ShownScene& scene;
        RendererStore& renderers;
    };
    // Refuses sheets that are too large, and folders that are there already.
    ImageExport(Tools tools, ImageOrder order);

    // Works for one frame, and shows how far the picture is. True when all are finished.
    bool advance(const gpu::TexturePtr& target);
    void add_time(double seconds) { spent_ += seconds; }

    const ImageOrder& order() const { return order_; }
    size_t done() const { return done_; }
    int samples() const { return picture_.samples(); }
    // At work on the picture, unless Voxeler makes it itself.
    const std::optional<ProgramRun>& program() const { return program_; }
    float progress() const;
    double spent() const { return spent_; }  // seconds
    Picture take_picture() { return std::move(picture_); }

private:
    bool trace_shot(const gpu::TexturePtr& target);
    bool render_shot();
    void write_shot();
    void finish();

    Tools tools_;
    ImageOrder order_;
    Image sheet_{};
    Picture picture_{};
    std::optional<ProgramRun> program_;
    std::optional<Vec3f> behind_;  // what the program shows
    size_t done_ = 0;
    double spent_ = 0.0;
};

}  // namespace vxl
