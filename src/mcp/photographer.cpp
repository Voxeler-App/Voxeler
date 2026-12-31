#include "photographer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <numbers>
#include <set>

#include "core/errors.hpp"
#include "framing.hpp"
#include "render/image_io.hpp"
#include "render/work_cost.hpp"

namespace vxl::mcp {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::seconds kLongest{30};  // clients often give up after a minute
constexpr double kPartTime = 0.1;             // in seconds, so that a slow sample does not keep the graphics chip from others

// Traces samples whole where they are fast enough, as every part of one has a cost of its own.
class Tracer {
public:
    Tracer(gpu::Device& device, Renderer& renderer) : device_(device), renderer_(renderer) {}

    void trace_part(Picture& picture, const RenderSettings& settings, const Sampling& sampling) {
        renderer_.find_noise(picture, settings, sampling);
        cost_.update();
        const double width = picture.size().x, height = picture.size().y;
        const int rows = static_cast<int>(std::min(cost_.pixels_in(kPartTime) / width, height));
        const int done = renderer_.trace(picture, rows == picture.size().y ? rows : std::max(rows - rows % kTileRows, kTileRows));
        // Later parts can take a lot longer, as in the next picture, so those with less to do teach nothing.
        const gpu::WorkTime time = device_.submit();
        if (!picture.focused()) cost_.add(done * width, time);
    }

private:
    gpu::Device& device_;
    Renderer& renderer_;
    WorkCost cost_{50e-9};
};

Camera camera_on(const Document& doc, const Subject& subject, const Shot& shot, int views) {
    Camera camera;
    camera.yaw = shot.yaw;
    camera.pitch = shot.pitch;
    return close_to(doc, subject, camera, static_cast<float>(shot.width) / static_cast<float>(shot.height), views);
}

// Shows a smaller part of the same picture.
Camera zoomed(const Camera& camera, float zoom) {
    constexpr float kHalfDegree = std::numbers::pi_v<float> / 360.0f;
    Camera out = camera;
    out.field_of_view = std::atan(std::tan(camera.field_of_view * kHalfDegree) / zoom) / kHalfDegree;
    return out;
}

}  // namespace

template <typename Work>
auto Photographer::in_studio(const Work& work) {
    try {
        if (!studio_) {
            auto device = gpu::create_offscreen_device();
            gpu::Device& chip = *device;
            studio_.emplace(Studio{std::move(device), Renderer(chip, gpu::Format::RGBA8)});
        }
        return work(*studio_->device, studio_->renderer);
    } catch (const GpuError&) {
        // Nothing on the chip can be trusted after a failure. The next picture starts anew.
        studio_.reset();
        throw;
    }
}

Photo Photographer::take(const Document& doc, const Shot& shot) {
    const std::vector<Instance> instances = flatten(doc, shot.frame);
    const Subject subject = subject_of(doc, instances, shot.object);
    const Camera camera = zoomed(camera_on(doc, subject, shot, 1), shot.zoom);
    const BrickMap map = brickmap_of_instances(doc, instances);
    const RenderSettings settings = render_settings_from(doc.render_objects);
    return in_studio([&](gpu::Device& device, Renderer& renderer) -> Photo {
        const auto target = device.create_texture({{shot.width, shot.height, 1}, gpu::Format::RGBA8, false, true});
        renderer.set_palette(doc.palette);
        int samples = 0;
        if (shot.samples == 0) {
            renderer.set_surroundings(map);
            EditViewOptions options;
            options.show_walls = false;
            renderer.draw_edit_view(target, camera, {subject.box, {}}, options);
        } else {
            renderer.set_scene(map, *doc.materials);
            const Sampling sampling{.most = shot.samples};
            Picture picture = renderer.create_picture(shot.width, shot.height, sampling);
            renderer.aim(picture, camera, settings);
            Tracer tracer(device, renderer);
            const auto end = Clock::now() + kLongest;
            while (picture.samples() < shot.samples && (picture.samples() == 0 || Clock::now() < end)) tracer.trace_part(picture, settings, sampling);
            samples = picture.samples();
            renderer.draw_picture(target, picture, settings, true, Transparency::Keep);
        }
        return {png_bytes(shot.width, shot.height, device.read_back(target)), samples};
    });
}

void Photographer::go_around(const Document& doc, const Turn& turn, const StopFlag& stop) {
    const Shot& shot = turn.first;
    const size_t pictures = turn.frames.size();
    std::vector<Instance> all;
    for (const int frame : std::set(turn.frames.begin(), turn.frames.end())) std::ranges::copy(flatten(doc, frame), std::back_inserter(all));
    const Subject subject = subject_of(doc, all, shot.object);
    const Camera first = zoomed(camera_on(doc, subject, shot, static_cast<int>(pictures)), shot.zoom);
    const Vec3f middle = (to_float(subject.box.lo) + to_float(subject.box.hi)) * 0.5f;
    const RenderSettings settings = render_settings_from(doc.render_objects);
    in_studio([&](gpu::Device& device, Renderer& renderer) {
        const auto target = device.create_texture({{shot.width, shot.height, 1}, gpu::Format::RGBA8, false, true});
        renderer.set_palette(doc.palette);
        const Sampling sampling{.most = shot.samples};
        Picture picture = renderer.create_picture(shot.width, shot.height, sampling);
        Tracer tracer(device, renderer);
        std::optional<std::vector<Instance>> shown;
        for (size_t i = 0; i < pictures; ++i) {
            if (std::vector<Instance> now = flatten(doc, turn.frames[i]); now != shown) {
                renderer.set_scene(brickmap_of_instances(doc, now), *doc.materials);
                shown = std::move(now);
            }
            const float turned = static_cast<float>(i) / static_cast<float>(pictures);
            const Camera camera = turned_to(first, middle, first.yaw + 2.0f * std::numbers::pi_v<float> * turned, first.pitch);
            renderer.aim(picture, camera, settings);
            while (picture.samples() < shot.samples) {
                go_on_unless(stop);
                tracer.trace_part(picture, settings, sampling);
                turn.on_progress((static_cast<double>(i) + static_cast<double>(picture.samples()) / shot.samples) / static_cast<double>(pictures));
            }
            renderer.draw_picture(target, picture, settings, true, Transparency::Keep);
            turn.on_picture(device.read_back(target));
        }
    });
}

}  // namespace vxl::mcp
