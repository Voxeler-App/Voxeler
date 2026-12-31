#include "render_page.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/sky_file.hpp"
#include "core/vox_io.hpp"
#include "render/image_io.hpp"
#include "save_target.hpp"
#include "widgets.hpp"

namespace vxl {

namespace {

struct OutputEntry {
    Output output;
    Icon icon;
    const char *name, *hint;
};
constexpr OutputEntry kOutputs[]{
    {Output::Image, Icon::Picture, "Image", "One picture"},
    {Output::Turntable, Icon::Turntable, "Turntable", "One full turn around the scene, as a video or as numbered images"},
    {Output::Animation, Icon::Film, "Animation", "Every animation frame, as numbered images"},
    {Output::Sprites, Icon::Sprites, "Sprites", "Small transparent pictures on one sheet. One row per side, one column per animation frame"},
};

struct LookEntry {
    Look look;
    Icon icon;
    const char* name;
};
constexpr LookEntry kLooks[]{{Look::Studio, Icon::Studio, "Studio"}, {Look::Daylight, Icon::Light, "Daylight"}, {Look::Sunset, Icon::Sunset, "Sunset"}, {Look::Night, Icon::Night, "Night"}};

struct QualityEntry {
    const char* name;
    int samples;
};
constexpr QualityEntry kQualities[]{{"Draft", 16}, {"Good", 64}, {"Best", 256}};

struct SizeEntry {
    const char* name;
    int width, height;
};
constexpr SizeEntry kSizes[]{{"HD, 1280 x 720", 1280, 720}, {"Full HD, 1920 x 1080", 1920, 1080}, {"4K, 3840 x 2160", 3840, 2160}, {"Square, 1080 x 1080", 1080, 1080}, {"Upright, 1080 x 1920", 1080, 1920}};

constexpr float kLabels = 90.0f;

std::string duration_text(double seconds) {
    if (seconds < 60.0) return std::to_string(std::max(1, static_cast<int>(std::lround(seconds)))) + " s";
    if (seconds < 5400.0) return std::to_string(static_cast<int>(std::lround(seconds / 60.0))) + " min";
    return std::to_string(static_cast<int>(std::lround(seconds / 3600.0))) + " h";
}

void row_label(const char* text) {
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
}

float row_width(int columns) {
    const float gaps = ImGui::GetStyle().ItemSpacing.x * static_cast<float>(columns - 1);
    return (ImGui::GetContentRegionAvail().x - kLabels - gaps) / static_cast<float>(columns);
}

// Fits the voxels of every frame, so nothing jumps or gets cut off.
Camera framed_animation(const Camera& camera, const Document& doc) {
    std::optional<Box> all;
    for (int f = 0; f <= last_frame(doc); ++f)
        for (const Instance& i : flatten(doc, f)) {
            const VoxelModel& model = model_at(doc, i.model);
            const auto content = content_bounds(model);
            if (!i.visible || !content) continue;
            all = joined(all, world_box(i, model.size(), *content));
        }
    if (!all) throw InvalidArgument("there is nothing visible to export");
    return framed(camera, to_float(all->lo), to_float(all->hi));
}

}  // namespace

RenderPage::RenderPage(Parts p) : device_(p.device), host_(p.host), editor_(p.editor), view_(p.view), renderer_(p.renderer), scene_(p.scene), path_(p.scene_path) {}

void RenderPage::begin_frame(double seconds, double gpu_time) {
    turning_ = turning_ && editor_.mode == Mode::Render && output_ == Output::Turntable && !exporting_;
    turned_ = turning_ ? std::fmod(turned_ + seconds * platform::kVideoRate / turntable_shots(), 1.0) : 0.0;
    if (exporting_) exporting_->add_time(seconds);
    live_.begin_frame(seconds, gpu_time);
}

int RenderPage::frame() const {
    return turning_ && turntable_plays() ? frame_at(editor_.document(), static_cast<int>(turned_ * turntable_shots()), platform::kVideoRate) : editor_.frame();
}

void RenderPage::send_again() {
    live_.forget_shown();
    shown_sky_.clear();
    show_sky(exporting_ ? exporting_->order().settings : editor_.render_settings());
}

bool RenderPage::draw(const gpu::TexturePtr& target) {
    const RenderSettings settings = editor_.render_settings();
    Camera camera = picture_camera();
    camera.yaw += kTurn * static_cast<float>(turned_);
    if (made_ && renderer_.still_shows(*made_, camera, settings)) {
        live_.show_finished(target, *made_, settings, sampling_.denoise);
        return false;
    }
    made_.reset();
    const Vec3i size{std::max(1, static_cast<int>(view_.size().x)), std::max(1, static_cast<int>(view_.size().y)), 1};
    return live_.show(target, size, camera, settings, sampling_);
}

bool RenderPage::continue_export(const gpu::TexturePtr& target) {
    try {
        const bool finished = exporting_->advance(target);
        // The news of another program bring the next frame.
        const bool more = !exporting_->program();
        if (!finished) return more;
        if (exporting_->order().path.empty()) made_ = exporting_->take_picture();
        stop_export();
        return more;
    } catch (const std::exception&) {
        stop_export();
        throw;
    }
}

std::string RenderPage::status() const {
    if (made_ && !exporting_) return "Finished picture. It goes away when the view or the scene change";
    if (!exporting_) return std::to_string(samples()) + " / " + std::to_string(sampling_.most);
    const ImageOrder& order = exporting_->order();
    if (exporting_->program()) {
        const OfflineProgress& p = exporting_->program()->progress();
        return std::string(order.engine->name) + "  " + (p.status.empty() ? std::to_string(static_cast<int>(p.done * 100.0f)) + "%" : p.status);
    }
    return std::to_string(samples()) + " / " + std::to_string(order.sampling.most) + "  saving image " + std::to_string(exporting_->done() + 1) + " of " + std::to_string(order.shots.size());
}

Camera RenderPage::picture_camera() const {
    Camera camera = view_.camera;
    camera.field_of_view = editor_.render_settings().field_of_view;
    return camera;
}

void RenderPage::drag_sun(float dx, float dy) {
    constexpr float kDegreesPerUnit = 0.35f;
    RenderSettings s = editor_.render_settings();
    s.sun_azimuth = std::fmod(s.sun_azimuth + dx * kDegreesPerUnit + 360.0f, 360.0f);
    s.sun_elevation = std::clamp(s.sun_elevation - dy * kDegreesPerUnit, kLowestSun, 90.0f);
    editor_.set_draft(editor_.document_with(s));
}

void RenderPage::use_sky_image(const std::filesystem::path& path) {
    if (exporting_) throw InvalidArgument("The sky image cannot be changed while images are being made.");
    renderer_.set_sky_image(read_hdr(path));
    RenderSettings settings = editor_.render_settings();
    settings.sky = SkyKind::Image;
    settings.sky_image = shown_sky_ = to_utf8(std::filesystem::absolute(path));
    editor_.apply(editor_.document_with(settings));
}

void RenderPage::show_sky(const RenderSettings& settings) {
    if (settings.sky != SkyKind::Image || settings.sky_image == shown_sky_) return;
    // Before it can fail, so that this is tried and reported once.
    shown_sky_ = settings.sky_image;
    renderer_.drop_sky_image();
    if (const auto file = sky_file(settings)) renderer_.set_sky_image(read_hdr(*file));
}

// What the picture is for and the way to get it stay in sight. Everything about how it looks scrolls below.
void RenderPage::panel(Vec3i view_pixels) {
    constexpr float kResult = 260.0f, kLeastSettings = 160.0f;
    const bool wide = ImGui::GetContentRegionAvail().x > 2.0f * kResult;
    if (wide) ImGui::BeginChild("result", {kResult, 0.0f});
    result_controls(view_pixels);
    if (wide) {
        ImGui::EndChild();
        ImGui::SameLine();
    } else {
        ImGui::Separator();
    }
    const bool apart = wide || ImGui::GetContentRegionAvail().y > kLeastSettings;
    if (apart) ImGui::BeginChild("settings");
    look_controls();
    if (apart) ImGui::EndChild();
}

void RenderPage::result_controls(Vec3i view_pixels) {
    ImGui::BeginDisabled(exporting_.has_value());
    const float tile = column_width(4);
    for (const OutputEntry& e : kOutputs) {
        if (e.output != Output::Image) ImGui::SameLine();
        if (tool_tile(e.icon, e.name, output_ == e.output, tile)) output_ = e.output;
        ImGui::SetItemTooltip("%s", e.hint);
    }
    renderer_choice();
    const float quality = row_width(3);
    for (const QualityEntry& q : kQualities) {
        if (choice(q.name, sampling_.most == q.samples, {quality, 0.0f})) sampling_.most = q.samples;
        ImGui::SetItemTooltip("Up to %d samples per pixel", q.samples);
        if (&q != std::end(kQualities) - 1) ImGui::SameLine();
    }
    row_label("Quality");
    if (output_ == Output::Sprites) sprite_controls();
    else size_controls(view_pixels);
    if (output_ == Output::Turntable) turntable_controls();
    ImGui::EndDisabled();
    result_actions();
}

void RenderPage::size_controls(Vec3i view_pixels) {
    const float arrow = ImGui::GetFrameHeight(), field = (ImGui::GetContentRegionAvail().x - kLabels - arrow - 2.0f * ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    for (const auto& [label, value] : {std::pair{"##width", &image_width_}, std::pair{"##height", &image_height_}}) {
        ImGui::SetNextItemWidth(field);
        ImGui::InputInt(label, value, 0);
        *value = std::clamp(*value, 1, 8192);
        ImGui::SameLine();
    }
    if (!ImGui::BeginCombo("Size", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge)) return;
    for (const SizeEntry& e : kSizes)
        if (ImGui::Selectable(e.name, image_width_ == e.width && image_height_ == e.height)) {
            image_width_ = e.width;
            image_height_ = e.height;
        }
    if (ImGui::Selectable("Like the view") && view_pixels != Vec3i{}) {
        // Videos need even numbers.
        image_width_ = std::clamp(view_pixels.x / 2 * 2, 2, 8192);
        image_height_ = std::clamp(view_pixels.y / 2 * 2, 2, 8192);
    }
    ImGui::EndCombo();
}

void RenderPage::sprite_controls() {
    ImGui::SetNextItemWidth(-kLabels);
    ImGui::SliderInt("Pixels", &sprite_size_, 8, 1024, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(-kLabels);
    ImGui::SliderInt("Sides", &sprite_directions_, 1, 16, "%d", ImGuiSliderFlags_AlwaysClamp);
}

void RenderPage::turntable_controls() {
    const float third = row_width(3);
    int seconds = std::max(1, static_cast<int>(std::lround(static_cast<double>(turntable_images_) / platform::kVideoRate)));
    const auto film = [&](const char* name, TurntableFile file) {
        if (!choice(name, turntable_file_ == file, {third, 0.0f})) return;
        turntable_file_ = file;
        turntable_images_ = seconds * platform::kVideoRate;
    };
    film("Video", TurntableFile::Video);
    ImGui::SameLine();
    film("GIF", TurntableFile::Gif);
    ImGui::SetItemTooltip("Plays on any page. Large ones make large files, so choose a small size");
    ImGui::SameLine();
    const bool images = choice("PNG", turntable_file_ == TurntableFile::Images, {third, 0.0f}) || turntable_file_ == TurntableFile::Images;
    ImGui::SetItemTooltip("Numbered images in a folder");
    if (images) turntable_file_ = TurntableFile::Images;
    row_label("Save as");
    ImGui::SetNextItemWidth(-kLabels);
    if (images) ImGui::SliderInt("Count", &turntable_images_, 2, 1000, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    else if (ImGui::SliderInt("Seconds", &seconds, 1, 30, "%d", ImGuiSliderFlags_AlwaysClamp)) turntable_images_ = seconds * platform::kVideoRate;
    if (last_frame(editor_.document()) == 0) return;
    ImGui::Checkbox("Play the animation", &play_in_turntable_);
    ImGui::SetItemTooltip("The turn takes about the time above, so that the animation ends where it began");
}

void RenderPage::result_actions() {
    if (const auto& download = renderers_.download()) {
        const OfflineProgress now = download->progress();
        ImGui::Text("Downloading %s", download->name().c_str());
        ImGui::ProgressBar(now.done, {-1.0f, 0.0f}, now.status.empty() ? nullptr : now.status.c_str());
        if (ImGui::Button("Cancel##download", {-1.0f, 0.0f})) renderers_.stop_download();
    }
    if (exporting_) return export_progress();
    if (engine_ && !renderers_.files_of(*engine_).folder) return download_controls();
    const float half = column_width(2), full = ImGui::GetContentRegionAvail().x;
    switch (output_) {
        case Output::Image:
            if (engine_) {
                if (icon_choice(Icon::Play, "Render now", false, half)) render_offline();
                ImGui::SetItemTooltip("Makes the picture and shows it here");
                ImGui::SameLine();
            }
            if (icon_choice(Icon::Save, "Save image...", true, engine_ ? half : full)) export_image();
            break;
        case Output::Turntable:
            if (icon_choice(turning_ ? Icon::Stop : Icon::Play, turning_ ? "Stop##turning" : "Preview", false, half)) turning_ = !turning_;
            ImGui::SetItemTooltip("Turns the view as it will be saved, starting from here");
            ImGui::SameLine();
            if (icon_choice(Icon::Save, "Save turn...", true, half)) export_turntable();
            break;
        case Output::Animation:
            ImGui::BeginDisabled(last_frame(editor_.document()) == 0);
            if (icon_choice(Icon::Save, "Save frames...", true, full)) export_animation();
            ImGui::EndDisabled();
            break;
        case Output::Sprites:
            if (icon_choice(Icon::Save, "Save sprite sheet...", true, full)) export_sprites();
            break;
    }
    result_estimate();
}

void RenderPage::result_estimate() {
    const int frames = last_frame(editor_.document()) + 1;
    if (output_ == Output::Animation && frames == 1) return ImGui::TextDisabled("Nothing is animated in this scene");
    const Vec3i size = output_ == Output::Sprites ? Vec3i{sprite_size_, sprite_size_, 1} : Vec3i{image_width_, image_height_, 1};
    const int count = output_ == Output::Turntable ? turntable_shots() : (output_ == Output::Animation ? frames : (output_ == Output::Sprites ? frames * sprite_directions_ : 1));
    std::string text = count == 1 ? "1 image" : std::to_string(count) + " images";
    // Nobody knows how long another renderer takes before it has made one.
    if (!engine_) text += ", about " + duration_text(live_.seconds_for(size, sampling_) * count);
    ImGui::TextDisabled("%s", text.c_str());
}

void RenderPage::look_controls() {
    RenderSettings s = editor_.render_settings();
    const auto track = [&](bool changed) {
        if (changed) editor_.set_draft(editor_.document_with(s));
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    };
    const auto once = [&](bool changed) {
        if (changed) editor_.apply(editor_.document_with(s));
    };
    const auto slider = [&](const char* label, float& value, float low, float high, ImGuiSliderFlags flags = 0) {
        ImGui::SetNextItemWidth(-kLabels);
        track(ImGui::SliderFloat(label, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp | flags));
    };
    const auto count = [&](const char* label, int& value, int low, int high) {
        ImGui::SetNextItemWidth(-kLabels);
        track(ImGui::SliderInt(label, &value, low, high, "%d", ImGuiSliderFlags_AlwaysClamp));
    };
    const auto color = [&](const char* label, Vec3f& value) {
        ImGui::SetNextItemWidth(-kLabels);
        track(ImGui::ColorEdit3(label, &value.x, ImGuiColorEditFlags_DisplayHex));
    };
    const auto part = [](const char* label, bool in_use) {
        const bool open = section(label, false);
        if (in_use) mark_in_use();
        // Opened low in the panel, its content would be out of sight.
        if (open && ImGui::IsItemToggledOpen() && ImGui::GetItemRectMin().y > ImGui::GetWindowPos().y + ImGui::GetWindowHeight() * 0.5f) ImGui::SetScrollHereY(0.3f);
        return open;
    };
    if (!begin_groups(230.0f)) return;
    next_group();
    const float tile = column_width(4);
    for (const LookEntry& e : kLooks) {
        if (e.look != Look::Studio) ImGui::SameLine();
        const RenderSettings ready = with_look(s, e.look);
        if (tool_tile(e.icon, e.name, ready == s, tile)) {
            s = ready;
            once(true);
        }
    }
    if (icon_choice(Icon::Move, "Move sun", moving_sun_, ImGui::GetContentRegionAvail().x)) moving_sun_ = !moving_sun_;
    ImGui::SetItemTooltip("Then drag in the view: sideways turns it, up raises it");
    next_group();
    if (part("Sun", false)) {
        slider("Brightness##sun", s.sun_intensity, 0.0f, 5.0f);
        slider("Softness", s.sun_size, 0.0f, 1.0f);
        color("Color##sun", s.sun_color);
        slider("Height##sun", s.sun_elevation, kLowestSun, 90.0f);
        slider("Direction", s.sun_azimuth, 0.0f, 360.0f);
        once(ImGui::Checkbox("Show disk", &s.sun_disk));
    }
    next_group();
    if (part("Sky", false)) {
        int sky = static_cast<int>(s.sky);
        ImGui::SetNextItemWidth(-kLabels);
        const bool changed_sky = ImGui::Combo("Type", &sky, "Plain\0Atmosphere\0HDR image\0");
        s.sky = static_cast<SkyKind>(sky);
        once(changed_sky);
        if (s.sky == SkyKind::Image) {
            if (ImGui::Button(renderer_.has_sky_image() ? "Replace image..." : "Choose image...", {-1.0f, 0.0f}))
                if (const auto path = host_.choose_open({"HDR image", "hdr"})) use_sky_image(*path);
            if (!s.sky_image.empty()) ImGui::TextDisabled("%s%s", renderer_.has_sky_image() ? "" : "Missing: ", to_utf8(from_utf8(s.sky_image).filename()).c_str());
            slider("Brightness##sky", s.image_intensity, 0.0f, 5.0f);
            slider("Turn", s.image_rotation, 0.0f, 1.0f);
        } else if (s.sky == SkyKind::Atmosphere) {
            slider("Air", s.rayleigh, 0.0f, 2.0f);
            color("Air color", s.rayleigh_color);
            slider("Haze", s.mie, 0.0f, 10.0f, ImGuiSliderFlags_Logarithmic);
            color("Haze color", s.mie_color);
            slider("Haze glow", s.mie_forward, 0.0f, 0.95f);
            slider("Ozone", s.ozone, 0.0f, 2.0f);
        } else {
            slider("Brightness##sky", s.sky_intensity, 0.0f, 5.0f);
            color("Color##sky", s.sky_color);
        }
    }
    next_group();
    if (part("Backdrop", false)) {
        once(ImGui::Checkbox("Ground", &s.ground));
        if (s.ground) color("Color##ground", s.ground_color);
        int backdrop = static_cast<int>(s.backdrop);
        ImGui::SetNextItemWidth(-kLabels);
        const bool changed = ImGui::Combo("Behind", &backdrop, "Sky\0Color\0Transparent\0Same as ground\0");
        s.backdrop = static_cast<Backdrop>(backdrop);
        once(changed);
        if (s.backdrop == Backdrop::Color) color("Color##backdrop", s.backdrop_color);
    }
    next_group();
    if (part("Camera", false)) {
        camera_controls();
        slider("View angle", s.field_of_view, 5.0f, 120.0f);
        slider("Blur", s.aperture, 0.0f, 8.0f);
        if (s.aperture > 0.0f) {
            count("Blades", s.blades, 0, 12);
            if (s.blades > 2) slider("Blade turn", s.blade_rotation, 0.0f, 1.0f);
        }
    }
    next_group();
    if (part("Fog", s.fog > 0.0f)) {
        slider("Amount##fog", s.fog, 0.0f, 1.0f);
        if (s.fog > 0.0f) {
            color("Color##fog", s.fog_color);
            slider("Height##fog", s.fog_height, 0.01f, 10.0f, ImGuiSliderFlags_Logarithmic);
            slider("Glow##fog", s.fog_forward, -0.9f, 0.9f);
            count("Scattering", s.scatter_bounces, 1, 32);
        }
    }
    next_group();
    if (part("Bloom", s.bloom_size > 0.0f)) {
        slider("Size##bloom", s.bloom_size, 0.0f, 1.0f);
        if (s.bloom_size > 0.0f) {
            slider("Strength##bloom", s.bloom_mix, 0.0f, 1.0f);
            slider("Threshold", s.bloom_threshold, 0.0f, 10.0f);
            slider("Stretch", s.bloom_stretch, 0.0f, 3.0f);
        }
    }
    next_group();
    if (part("Lines", s.show_edges || s.show_grid)) {
        once(ImGui::Checkbox("Edges", &s.show_edges));
        if (s.show_edges) {
            slider("Width##edges", s.edge_width, 0.01f, 0.5f);
            color("Color##edges", s.edge_color);
        }
        once(ImGui::Checkbox("Grid", &s.show_grid));
        if (s.show_grid) {
            slider("Width##grid", s.grid_width, 0.005f, 0.25f);
            int spacing = static_cast<int>(s.grid_spacing);
            ImGui::SetNextItemWidth(-kLabels);
            const bool spaced = ImGui::SliderInt("Spacing", &spacing, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
            s.grid_spacing = static_cast<float>(spacing);
            track(spaced);
            color("Color##grid", s.grid_color);
        }
    }
    next_group();
    if (part("Film", false)) {
        slider("Exposure", s.exposure, 0.05f, 10.0f, ImGuiSliderFlags_Logarithmic);
        slider("Vignette", s.vignette, 0.0f, 1.0f);
        slider("Gamma", s.gamma, 1.0f, 3.0f);
        once(ImGui::Checkbox("Filmic", &s.filmic));
    }
    next_group();
    if (part("Sampling", false)) {
        count("Bounces", s.bounces, 1, 16);
        ImGui::SetNextItemWidth(-kLabels);
        ImGui::SliderInt("Samples", &sampling_.most, 1, 8192, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
        ImGui::Checkbox("Denoise", &sampling_.denoise);
        ImGui::Checkbox("Adaptive", &sampling_.adaptive);
        ImGui::SetItemTooltip("Stops where no noise shows any more, and goes on with the rest. Samples is the most a pixel gets");
        ImGui::Checkbox("Even samples", &sampling_.even);
        ImGui::SetItemTooltip("Spreads the samples of a pixel evenly instead of at random, which leaves less noise");
    }
    end_groups();
}

void RenderPage::camera_controls() {
    int projection = static_cast<int>(view_.camera.projection);
    ImGui::SetNextItemWidth(-kLabels);
    if (ImGui::Combo("Projection", &projection, "Perspective\0Orthographic\0Isometric\0Panorama\0")) view_.camera.projection = static_cast<Projection>(projection);
    const float width = column_width(5);
    for (int slot = 1; slot <= 10; ++slot) {
        const int id = slot % 10;
        if (slot % 5 != 1) ImGui::SameLine();
        const bool filled = ViewControl::stored(editor_, id).has_value();
        if (choice((std::to_string(id) + "##view").c_str(), filled, {width, 0.0f})) {
            if (ImGui::GetIO().KeyShift || !filled) view_.store(editor_, id);
            else view_.recall(editor_, id);
        }
        ImGui::SetItemTooltip(filled ? "Go to this view. Shift+click replaces it" : "Store the current view here");
    }
}

void RenderPage::renderer_choice() {
    ImGui::SetNextItemWidth(-kLabels);
    if (ImGui::BeginCombo("Renderer", engine_ ? engine_->name : "Voxeler")) {
        if (ImGui::IsWindowAppearing()) renderers_.look_again();
        if (ImGui::Selectable("Voxeler", !engine_)) engine_ = nullptr;
        for (const OfflineEngine& e : offline_engines()) {
            if (ImGui::Selectable(e.name, engine_ == &e)) engine_ = &e;
            ImGui::SetItemTooltip("%s %s", e.origin, e.limits);
            if (renderers_.files_of(e).folder) continue;
            ImGui::SameLine();
            ImGui::TextDisabled("not downloaded");
        }
        ImGui::EndCombo();
    }
    if (!engine_) return;
    ImGui::SetItemTooltip("%s", engine_->limits);
    if (!renderers_.can_remove(*engine_)) return;
    ImGui::SameLine();
    ImGui::BeginDisabled(downloading());
    if (icon_button(Icon::Trash, "Remove this renderer", ImGui::GetContentRegionAvail().x)) unwanted_ = engine_;
    ImGui::EndDisabled();
}

void RenderPage::download_controls() {
    if (!renderer_part(engine_->part)) return ImGui::TextWrapped("%s is not available for this system yet.", engine_->name);
    if (downloading()) return;
    uint64_t bytes = 0;
    for (const RendererPart& part : renderers_.files_of(*engine_).missing) bytes += part.bytes;
    if (ImGui::Button(("Download (" + std::to_string((bytes + 500000) / 1000000) + " MB)###download").c_str(), {-1.0f, 0.0f})) renderers_.start_download(*engine_);
    ImGui::SetItemTooltip("From github.com and pythonhosted.org. Only this download goes online, and nothing about you or your scene is sent");
    ImGui::TextWrapped("%s %s", engine_->origin, engine_->limits);
}

void RenderPage::export_progress() {
    const float done = exporting_->progress();
    ImGui::ProgressBar(done, {-1.0f, 0.0f});
    if (icon_choice(Icon::Stop, "Cancel", false, ImGui::GetContentRegionAvail().x)) return stop_export();
    std::string text = "Image " + std::to_string(exporting_->done() + 1) + " of " + std::to_string(exporting_->order().shots.size());
    if (done > 0.02f) text += ", " + duration_text(exporting_->spent() * (1.0 - done) / done) + " left";
    ImGui::TextDisabled("%s", text.c_str());
}

// Files

void RenderPage::start_export(ImageOrder order) {
    follow_sky();
    order.engine = engine_;
    order.doc = editor_.document();
    order.settings = editor_.render_settings();
    exporting_.emplace(ImageExport::Tools{device_, host_, renderer_, live_, scene_, renderers_}, std::move(order));
    made_.reset();
}

void RenderPage::stop_export() {
    if (!exporting_) return;
    exporting_.reset();
    scene_.leave_picture();
}

void RenderPage::render_offline() { start_export({{}, image_width_, image_height_, sampling_, {{picture_camera(), editor_.frame()}}}); }

void RenderPage::export_image() {
    const auto path = choose_target(host_, path_, {"PNG image", "png"}, "render");
    if (!path) return;
    if (made_) {
        // What is on screen, with the film as it is now.
        const Vec3i size = made_->size();
        return write_file(*path, png_bytes(size.x, size.y, pixels_of(device_, renderer_, *made_, editor_.render_settings(), sampling_.denoise)));
    }
    start_export({*path, image_width_, image_height_, sampling_, {{picture_camera(), editor_.frame()}}});
}

void RenderPage::export_turntable() {
    const bool transparent = editor_.render_settings().backdrop == Backdrop::Transparent;
    const bool video = turntable_file_ == TurntableFile::Video;
    if (video && transparent) throw InvalidArgument("A video cannot be transparent. Choose another backdrop, or save the turntable as a GIF or images.");
    if (video && (image_width_ % 2 || image_height_ % 2)) throw InvalidArgument("A video needs an even width and height.");
    const std::map<TurntableFile, platform::FileType> types{{TurntableFile::Video, {"MP4 video", "mp4"}}, {TurntableFile::Gif, {"Animated GIF", "gif"}}, {TurntableFile::Images, {"Image folder", "png"}}};
    const auto path = choose_target(host_, path_, types.at(turntable_file_), "scene", "_turntable");
    if (!path) return;
    std::vector<Shot> shots(static_cast<size_t>(turntable_shots()), {picture_camera(), editor_.frame()});
    for (size_t i = 0; i < shots.size(); ++i) {
        shots[i].camera.yaw += kTurn * static_cast<float>(i) / static_cast<float>(shots.size());
        if (turntable_plays()) shots[i].frame = frame_at(editor_.document(), static_cast<int>(i), platform::kVideoRate);
    }
    ImageOrder job{*path, image_width_, image_height_, sampling_, std::move(shots)};
    if (turntable_file_ != TurntableFile::Images) job.video = host_.start_video(*path, {image_width_, image_height_, platform::kVideoRate, transparent});
    start_export(std::move(job));
}

void RenderPage::export_animation() {
    const auto path = choose_target(host_, path_, {"Image folder", "png"}, "scene", "_frames");
    if (!path) return;
    std::vector<Shot> shots;
    for (int f = 0; f <= last_frame(editor_.document()); ++f) shots.push_back({picture_camera(), f});
    start_export({*path, image_width_, image_height_, sampling_, std::move(shots)});
}

// One row per direction, one column per animation frame.
void RenderPage::export_sprites() {
    const auto path = choose_target(host_, path_, {"Sprite sheet", "png"}, "scene", "_sprites");
    if (!path) return;
    Camera view = framed_animation(picture_camera(), editor_.document());
    if (view.projection == Projection::Isometric) {
        view.pitch = std::asin(1.0f / std::sqrt(3.0f));
        view.yaw = (std::floor(view.yaw / (kTurn / 4.0f)) + 0.5f) * kTurn / 4.0f;
    }
    view.projection = Projection::Orthographic;
    const int frames = last_frame(editor_.document()) + 1;
    std::vector<Shot> shots;
    for (int d = 0; d < sprite_directions_; ++d)
        for (int f = 0; f < frames; ++f) {
            shots.push_back({view, f});
            shots.back().camera.yaw += kTurn * static_cast<float>(d) / static_cast<float>(sprite_directions_);
        }
    start_export({*path, sprite_size_, sprite_size_, sampling_, std::move(shots), frames, true});
}

}  // namespace vxl
