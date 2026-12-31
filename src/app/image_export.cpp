#include "image_export.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/sky_file.hpp"
#include "core/vox_io.hpp"
#include "render/image_io.hpp"

namespace vxl {
namespace {

constexpr int kMaxSheetSide = 16384;

std::filesystem::path numbered(size_t i) {
    std::array<char, 16> name{};
    std::snprintf(name.data(), name.size(), "%04zu.png", i);
    return name.data();
}

}  // namespace

std::vector<std::byte> pixels_of(gpu::Device& device, Renderer& renderer, Picture& picture, const RenderSettings& settings, bool denoise) {
    const auto target = device.create_texture({picture.size(), gpu::Format::RGBA8, false, true});
    renderer.draw_picture(target, picture, settings, denoise, Transparency::Keep);
    return device.read_back(target);
}

ImageExport::ImageExport(Tools tools, ImageOrder order) : tools_(tools), order_(std::move(order)) {
    if (order_.shots.size() > 1 && order_.columns == 0 && !order_.video) {
        order_.path.replace_extension();
        if (std::filesystem::exists(order_.path)) throw FileError(to_utf8(order_.path.filename()) + " already exists here. Choose another name for the image folder.");
        std::filesystem::create_directory(order_.path);
    }
    if (order_.columns > 0) {
        const int rows = (static_cast<int>(order_.shots.size()) + order_.columns - 1) / order_.columns;
        sheet_ = {order_.width * order_.columns, order_.height * rows, {}};
        if (sheet_.width > kMaxSheetSide || sheet_.height > kMaxSheetSide) throw InvalidArgument("the sheet would be larger than " + std::to_string(kMaxSheetSide) + " pixels");
        sheet_.pixels.resize(static_cast<size_t>(sheet_.width) * static_cast<size_t>(sheet_.height));
    }
    if (order_.transparent) order_.settings.backdrop = Backdrop::Transparent;
    // So that what is wrong with the scene stops the export.
    tools_.scene.try_again();
}

bool ImageExport::advance(const gpu::TexturePtr& target) {
    tools_.scene.show_picture(order_.doc, order_.shots[done_].frame);
    if (!(order_.engine ? render_shot() : trace_shot(target))) return false;
    if (order_.path.empty()) return true;
    write_shot();
    if (++done_ < order_.shots.size()) return false;
    finish();
    return true;
}

bool ImageExport::trace_shot(const gpu::TexturePtr& target) {
    if (picture_.size() != Vec3i{order_.width, order_.height, 1}) picture_ = tools_.renderer.create_picture(order_.width, order_.height);
    tools_.live.advance(target, picture_, order_.shots[done_].camera, order_.settings, order_.samples, order_.denoise);
    return picture_.samples() >= order_.samples;
}

bool ImageExport::render_shot() {
    const auto& [camera, frame] = order_.shots[done_];
    if (!program_) {
        tools_.renderers.look_again();
        const auto& files = tools_.renderers.files_of(*order_.engine).folder;
        if (!files) throw ProgramError(std::string(order_.engine->name) + " is not on this computer yet. Download it under Renderer first.");
        const auto sky_image = sky_file(order_.settings);
        const std::optional<SkyImage> sky = order_.settings.sky == SkyKind::Image && sky_image ? std::optional(read_hdr(*sky_image)) : std::nullopt;
        const OfflineScene scene = offline_scene(order_.doc, frame, {camera, order_.width, order_.height, order_.samples, order_.denoise}, order_.settings, sky);
        behind_ = backdrop_light(scene);
        program_.emplace(tools_.host, order_.engine->name, [&](const std::filesystem::path& folder) { return write_job(*order_.engine, scene, folder, *files); });
    }
    if (!program_->update()) return false;
    const LightImage light = read_light(program_->folder(), order_.width, order_.height);
    program_.reset();
    picture_ = tools_.renderer.picture_of(before_backdrop(light, behind_), camera, order_.settings);
    return true;
}

void ImageExport::write_shot() {
    const std::vector<std::byte> pixels = pixels_of(tools_.device, tools_.renderer, picture_, order_.settings, order_.denoise);
    if (order_.video) {
        order_.video->add(pixels);
    } else if (order_.columns > 0) {
        const size_t row_bytes = static_cast<size_t>(order_.width) * sizeof(Rgba), columns = static_cast<size_t>(order_.columns);
        const size_t left = done_ % columns * static_cast<size_t>(order_.width), top = done_ / columns * static_cast<size_t>(order_.height);
        const std::span<std::byte> sheet = std::as_writable_bytes(std::span(sheet_.pixels));
        for (size_t y = 0; y < static_cast<size_t>(order_.height); ++y)
            std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(y * row_bytes), row_bytes, sheet.begin() + static_cast<std::ptrdiff_t>(((top + y) * static_cast<size_t>(sheet_.width) + left) * sizeof(Rgba)));
    } else {
        write_file(order_.shots.size() == 1 ? order_.path : order_.path / numbered(done_), png_bytes(order_.width, order_.height, pixels));
    }
}

void ImageExport::finish() {
    if (order_.video) order_.video->finish();
    if (order_.columns > 0) write_image(order_.path, sheet_);
}

float ImageExport::progress() const {
    const float part = program_ ? program_->progress().done : static_cast<float>(picture_.samples()) / static_cast<float>(order_.samples);
    return (static_cast<float>(done_) + part) / static_cast<float>(order_.shots.size());
}

}  // namespace vxl
