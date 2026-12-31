#include "photographer.hpp"

#include <chrono>
#include <cmath>
#include <numbers>

#include "core/errors.hpp"
#include "framing.hpp"
#include "render/image_io.hpp"

namespace vxl::mcp {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::chrono::seconds kLongest{30};  // clients often give up after a minute
constexpr int kParts = 8;                     // of a sample, so that a slow one does not keep the graphics chip for too long

void trace_part(gpu::Device& device, Renderer& renderer, Picture& picture) {
    renderer.trace(picture, (picture.size().y + kParts - 1) / kParts);
    device.submit();
}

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
            Picture picture = renderer.create_picture(shot.width, shot.height);
            renderer.aim(picture, camera, settings);
            const auto end = Clock::now() + kLongest;
            while (picture.samples() < shot.samples && (picture.samples() == 0 || Clock::now() < end)) trace_part(device, renderer, picture);
            samples = picture.samples();
            renderer.draw_picture(target, picture, settings, true, Transparency::Keep);
        }
        return {png_bytes(shot.width, shot.height, device.read_back(target)), samples};
    });
}

void Photographer::go_around(const Document& doc, const Turn& turn, const StopFlag& stop) {
    const Shot& shot = turn.first;
    const std::vector<Instance> instances = flatten(doc, shot.frame);
    const Subject subject = subject_of(doc, instances, shot.object);
    const Camera first = zoomed(camera_on(doc, subject, shot, turn.pictures), shot.zoom);
    const Vec3f middle = (to_float(subject.box.lo) + to_float(subject.box.hi)) * 0.5f;
    const BrickMap map = brickmap_of_instances(doc, instances);
    const RenderSettings settings = render_settings_from(doc.render_objects);
    in_studio([&](gpu::Device& device, Renderer& renderer) {
        const auto target = device.create_texture({{shot.width, shot.height, 1}, gpu::Format::RGBA8, false, true});
        renderer.set_palette(doc.palette);
        renderer.set_scene(map, *doc.materials);
        Picture picture = renderer.create_picture(shot.width, shot.height);
        for (int i = 0; i < turn.pictures; ++i) {
            const Camera camera = turned_to(first, middle, first.yaw + 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(turn.pictures), first.pitch);
            renderer.aim(picture, camera, settings);
            while (picture.samples() < shot.samples) {
                go_on_unless(stop);
                trace_part(device, renderer, picture);
                turn.on_progress((i + static_cast<double>(picture.samples()) / shot.samples) / turn.pictures);
            }
            renderer.draw_picture(target, picture, settings, true, Transparency::Keep);
            turn.on_picture(device.read_back(target));
        }
    });
}

}  // namespace vxl::mcp
