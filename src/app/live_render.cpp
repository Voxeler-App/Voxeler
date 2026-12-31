#include "live_render.hpp"

#include <algorithm>
#include <cmath>

namespace vxl {
namespace {

constexpr double kRest = 0.15;            // without movement, before the full size starts
constexpr double kSavingTime = 0.040;     // per frame, while a picture is saved
constexpr double kSavingGain = 1.0;       // the time is for the picture, not for showing how far it is
constexpr double kUntimedPixels = 1e6;    // per frame, while a picture is saved without a clock
constexpr double kSizeStep = 1.2;         // between preview sizes
constexpr double kLeastScale = 0.125;     // of a preview, to the full size
constexpr double kMostOverdrive = 1.25;   // of a preview, to the time it should take

double pixel_count(Vec3i size) { return static_cast<double>(volume(size)); }
Vec3i scaled_size(Vec3i full, double scale) { return {std::max(1, static_cast<int>(full.x * scale)), std::max(1, static_cast<int>(full.y * scale)), 1}; }

}  // namespace

void LiveRender::begin_frame(double seconds, double gpu_time) {
    clock_ += seconds;
    gpu_time_ = gpu_time;
    tracing_.update();
    focused_.update();
    finishing_.update();
}

bool LiveRender::show(const gpu::TexturePtr& target, Vec3i size, const Camera& camera, const RenderSettings& settings, const Sampling& sampling) {
    const int samples = sampling.most;
    if (still_.size() != size || !still_.follows(sampling)) {
        still_ = renderer_.create_picture(size.x, size.y, sampling);
        preview_ = {};
    }
    const double pixels = pixel_count(size);
    if (gpu_time_ == 0.0 || picture_cost(size) <= gpu_time_) {
        renderer_.aim(still_, camera, settings);
        const double fits = gpu_time_ == 0.0 ? 1.0 : std::floor((gpu_time_ - finishing_.of(pixels)) / cost_of(still_).of(pixels));
        trace_pixels(still_, pixels * std::max(1.0, fits), settings, sampling);
        draw(target, still_, settings, sampling);
        return still_.samples() < samples;
    }
    if (preview_.samples() == 0 || renderer_.aim(preview_, camera, settings)) {
        moved_at_ = clock_;
        if (const Vec3i fitting = preview_size(size); preview_.size() != fitting) preview_ = renderer_.create_picture(fitting.x, fitting.y, sampling);
        renderer_.aim(preview_, camera, settings);
    }
    if (clock_ - moved_at_ < kRest) {
        trace_pixels(preview_, pixel_count(preview_.size()), settings, sampling);
        draw(target, preview_, settings, sampling);
        return true;
    }
    renderer_.aim(still_, camera, settings);
    const double spent = still_.samples() > 0 ? draw(target, still_, settings, sampling) : 0.0;
    trace(still_, gpu_time_ - spent, settings, sampling);
    // The last sample is drawn in the next frame.
    return still_.samples() < samples || !shown_ || shown_->samples != still_.samples();
}

void LiveRender::advance(const gpu::TexturePtr& target, Picture& picture, const Camera& camera, const RenderSettings& settings, const Sampling& sampling) {
    renderer_.aim(picture, camera, settings);
    if (gpu_time_ == 0.0) trace_pixels(picture, kUntimedPixels, settings, sampling);
    else trace(picture, kSavingTime, settings, sampling);
    if (picture.samples() > 0) draw(target, picture, settings, sampling, kSavingGain);
}

double LiveRender::seconds_for(Vec3i size, const Sampling& sampling) const {
    const double pixels = pixel_count(size);
    const int whole = sampling.adaptive ? std::min(sampling.most, Sampling::kLeast) : sampling.most;
    return tracing_.of(pixels) * whole + std::min(focused_.of(pixels), tracing_.of(pixels)) * (sampling.most - whole);
}

double LiveRender::picture_cost(Vec3i size) const { return tracing_.of(pixel_count(size)) + finishing_.of(pixel_count(size)); }

// The largest size that fits in one frame. The GPU slows down until its work about fills the frame, so there is
// room to grow even when it looks busy. Small steps let it speed up on the way.
Vec3i LiveRender::preview_size(Vec3i full) const {
    for (double scale = 1.0 / kSizeStep; scale > kLeastScale; scale /= kSizeStep) {
        const Vec3i size = scaled_size(full, scale);
        // The margin keeps the size from flipping back and forth.
        if (picture_cost(size) <= gpu_time_ * (size == preview_.size() ? kMostOverdrive : 0.85 * kMostOverdrive)) return size;
    }
    return scaled_size(full, kLeastScale);
}

void LiveRender::trace(Picture& picture, double time, const RenderSettings& settings, const Sampling& sampling) { trace_pixels(picture, cost_of(picture).pixels_in(time), settings, sampling); }

void LiveRender::trace_pixels(Picture& picture, double pixels, const RenderSettings& settings, const Sampling& sampling) {
    const int height = picture.size().y;
    const double width = picture.size().x;
    auto rows = static_cast<int64_t>(pixels / width);
    rows = std::max<int64_t>(rows - rows % height % kTileRows, kTileRows);
    device_.submit();
    WorkCost& cost = cost_of(picture);
    double traced = 0.0;
    while (rows > 0 && picture.samples() < sampling.most) {
        renderer_.find_noise(picture, settings, sampling);
        const int done = renderer_.trace(picture, static_cast<int>(std::min<int64_t>(rows, height)));
        traced += done * width;
        rows -= done;
    }
    if (traced > 0.0) cost.add(traced, device_.submit());
}

bool LiveRender::is_outdated(const Shown& next, int wanted, double gain) const {
    if (!shown_) return true;
    Shown same = next;
    same.samples = shown_->samples;
    if (same != *shown_) return true;
    // Filtering costs as much as tracing, and one more sample soon makes no difference.
    const int gained = next.samples - shown_->samples;
    return gained > 0 && (gained > static_cast<int>(shown_->samples * gain) || next.samples >= wanted);
}

double LiveRender::draw(const gpu::TexturePtr& target, Picture& picture, const RenderSettings& settings, const Sampling& sampling, double gain) {
    const Shown next{target.get(), picture.take(), picture.samples(), settings, sampling.denoise};
    if (!is_outdated(next, sampling.most, gain)) return 0.0;
    shown_ = next;
    renderer_.draw_picture(target, picture, settings, sampling.denoise, Transparency::Checkerboard);
    const double pixels = pixel_count(picture.size());
    finishing_.add(pixels, device_.submit());
    return finishing_.of(pixels);
}

}  // namespace vxl
