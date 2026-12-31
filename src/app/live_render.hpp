#pragma once

#include <optional>

#include "render/renderer.hpp"
#include "render/work_cost.hpp"

namespace vxl {

// Shows a picture that gets clearer while nothing moves, within the time the GPU has for each frame.
class LiveRender {
public:
    LiveRender(gpu::Device& device, Renderer& renderer) : device_(device), renderer_(renderer) {}

    // GPU time is in seconds per frame. With 0 every frame traces one whole sample, however long it takes.
    void begin_frame(double seconds, double gpu_time);
    // Returns true while there is more to trace.
    bool show(const gpu::TexturePtr& target, Vec3i size, const Camera& camera, const RenderSettings& settings, int samples, bool denoise);
    int samples() const { return still_.samples(); }
    // What a picture will take, going by the work so far.
    double seconds_for(Vec3i size, int samples) const;

    // Shows a finished picture.
    void show_finished(const gpu::TexturePtr& target, Picture& picture, const RenderSettings& settings, bool denoise) { draw(target, picture, settings, picture.samples(), denoise); }

    // Works on a picture to be saved, in longer steps, and shows how far it is.
    void advance(const gpu::TexturePtr& target, Picture& picture, const Camera& camera, const RenderSettings& settings, int samples, bool denoise);
    // Something else was drawn to the target.
    void forget_shown() { shown_.reset(); }

private:
    static constexpr double kVisibleGain = 0.125;
    struct Shown {
        const gpu::Texture* target;
        int take, samples;
        RenderSettings settings;
        bool denoise;
        friend bool operator==(const Shown&, const Shown&) = default;
    };

    double picture_cost(Vec3i size) const;
    Vec3i preview_size(Vec3i full) const;
    void trace(Picture& picture, double pixels, int samples);
    bool is_outdated(const Shown& next, int wanted, double gain) const;
    // Skips pictures with hardly more samples than the one shown, by a gain of so many times as many. Returns the GPU time it takes.
    double draw(const gpu::TexturePtr& target, Picture& picture, const RenderSettings& settings, int wanted, bool denoise, double gain = kVisibleGain);

    gpu::Device& device_;
    Renderer& renderer_;
    WorkCost tracing_{50e-9}, finishing_{15e-9};
    Picture still_, preview_;  // the full size, and what fits in one frame
    std::optional<Shown> shown_;
    double clock_ = 0.0, moved_at_ = 0.0;
    double gpu_time_ = 0.0;
};

}  // namespace vxl
