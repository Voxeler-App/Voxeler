#include "live_render.hpp"

#include <algorithm>
#include <cmath>

namespace vxl {
namespace {

constexpr double kRest = 0.15;            // without movement, before the full size starts
constexpr double kSavingTime = 0.040;     // per frame, while a picture is saved
constexpr double kUntimedPixels = 1e6;    // per frame, while a picture is saved without a clock
constexpr int kBandRows = 32;             // graphics chips work in tiles, and part of a row of tiles costs as much as all of it
constexpr size_t kMostRunning = 8;
constexpr double kSizeStep = 1.2;         // between preview sizes
constexpr double kLeastScale = 0.125;     // of a preview, to the full size
constexpr double kMostOverdrive = 1.25;   // of a preview, to the time it should take

double pixel_count(Vec3i size) { return static_cast<double>(volume(size)); }
Vec3i scaled_size(Vec3i full, double scale) { return {std::max(1, static_cast<int>(full.x * scale)), std::max(1, static_cast<int>(full.y * scale)), 1}; }

}  // namespace

void WorkCost::add(double pixels, gpu::WorkTime time) {
    running_.push_back({pixels, std::move(time)});
    if (running_.size() > kMostRunning) running_.pop_front();
}

void WorkCost::update() {
    while (!running_.empty() && *running_.front().time > 0.0) {
        const double measured = *running_.front().time / running_.front().pixels;
        // A frame that comes late is worse than one with fewer pixels.
        seconds_ += (measured > seconds_ ? 0.6 : 0.15) * (measured - seconds_);
        running_.pop_front();
    }
}

void LiveRender::begin_frame(double seconds, double gpu_time) {
    clock_ += seconds;
    gpu_time_ = gpu_time;
    tracing_.update();
    finishing_.update();
}

bool LiveRender::show(const gpu::TexturePtr& target, Vec3i size, const Camera& camera, const RenderSettings& settings, int samples, bool denoise) {
    if (still_.size() != size) {
        still_ = renderer_.create_picture(size.x, size.y);
        preview_ = {};
    }
    const double pixels = pixel_count(size);
    if (gpu_time_ == 0.0 || picture_cost(size) <= gpu_time_) {
        renderer_.aim(still_, camera, settings);
        const double fits = gpu_time_ == 0.0 ? 1.0 : std::floor((gpu_time_ - finishing_.of(pixels)) / tracing_.of(pixels));
        trace(still_, pixels * std::max(1.0, fits), samples);
        draw(target, still_, settings, samples, denoise);
        return still_.samples() < samples;
    }
    if (preview_.samples() == 0 || renderer_.aim(preview_, camera, settings)) {
        moved_at_ = clock_;
        if (const Vec3i fitting = preview_size(size); preview_.size() != fitting) preview_ = renderer_.create_picture(fitting.x, fitting.y);
        renderer_.aim(preview_, camera, settings);
    }
    if (clock_ - moved_at_ < kRest) {
        trace(preview_, pixel_count(preview_.size()), preview_.samples() + 1);
        draw(target, preview_, settings, samples, denoise);
        return true;
    }
    renderer_.aim(still_, camera, settings);
    const double spent = still_.samples() > 0 ? draw(target, still_, settings, samples, denoise) : 0.0;
    trace(still_, tracing_.pixels_in(gpu_time_ - spent), samples);
    // The last sample is drawn in the next frame.
    return still_.samples() < samples || !shown_ || shown_->samples != still_.samples();
}

void LiveRender::advance(const gpu::TexturePtr& target, Picture& picture, const Camera& camera, const RenderSettings& settings, int samples, bool denoise) {
    renderer_.aim(picture, camera, settings);
    trace(picture, gpu_time_ == 0.0 ? kUntimedPixels : tracing_.pixels_in(kSavingTime), samples);
    if (picture.samples() > 0) draw(target, picture, settings, samples, denoise);
}

double LiveRender::seconds_for(Vec3i size, int samples) const { return tracing_.of(pixel_count(size)) * samples; }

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

void LiveRender::trace(Picture& picture, double pixels, int samples) {
    const int height = picture.size().y;
    const double width = picture.size().x;
    auto rows = static_cast<int64_t>(pixels / width);
    rows = std::max<int64_t>(rows - rows % height % kBandRows, kBandRows);
    device_.submit();
    double traced = 0.0;
    while (rows > 0 && picture.samples() < samples) {
        const int done = renderer_.trace(picture, static_cast<int>(std::min<int64_t>(rows, height)));
        traced += done * width;
        rows -= done;
    }
    if (traced > 0.0) tracing_.add(traced, device_.submit());
}

bool LiveRender::is_outdated(const Shown& next, int wanted) const {
    if (!shown_) return true;
    Shown same = next;
    same.samples = shown_->samples;
    if (same != *shown_) return true;
    // Filtering costs as much as tracing, and one more sample soon makes no difference.
    const int gained = next.samples - shown_->samples;
    return gained > 0 && (gained > shown_->samples / 8 || next.samples >= wanted);
}

double LiveRender::draw(const gpu::TexturePtr& target, const Picture& picture, const RenderSettings& settings, int wanted, bool denoise) {
    const Shown next{target.get(), picture.take(), picture.samples(), settings, denoise};
    if (!is_outdated(next, wanted)) return 0.0;
    shown_ = next;
    renderer_.draw_picture(target, picture, settings, denoise, Transparency::Checkerboard);
    const double pixels = pixel_count(picture.size());
    finishing_.add(pixels, device_.submit());
    return finishing_.of(pixels);
}

}  // namespace vxl
