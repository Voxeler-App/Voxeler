#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "app.hpp"
#include "core/paths.hpp"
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
constexpr QualityEntry kQualities[]{{"Draft", 64}, {"Good", 256}, {"Best", 1024}};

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

}  // namespace

// What the picture is for and the way to get it stay in sight. Everything about how it looks scrolls below.
void App::render_inspector() {
    constexpr float kResult = 260.0f, kLeastSettings = 160.0f;
    const bool wide = ImGui::GetContentRegionAvail().x > 2.0f * kResult;
    if (wide) ImGui::BeginChild("result", {kResult, 0.0f});
    result_controls();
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

void App::result_controls() {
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
        if (choice(q.name, max_samples_ == q.samples, {quality, 0.0f})) max_samples_ = q.samples;
        ImGui::SetItemTooltip("%d samples per pixel", q.samples);
        if (&q != std::end(kQualities) - 1) ImGui::SameLine();
    }
    row_label("Quality");
    if (output_ == Output::Sprites) sprite_controls();
    else size_controls();
    if (output_ == Output::Turntable) turntable_controls();
    ImGui::EndDisabled();
    result_actions();
}

void App::size_controls() {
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
    if (ImGui::Selectable("Like the view") && view_texture_) {
        // Videos need even numbers.
        image_width_ = std::clamp(view_texture_->desc().size.x / 2 * 2, 2, 8192);
        image_height_ = std::clamp(view_texture_->desc().size.y / 2 * 2, 2, 8192);
    }
    ImGui::EndCombo();
}

void App::sprite_controls() {
    ImGui::SetNextItemWidth(-kLabels);
    ImGui::SliderInt("Pixels", &sprite_size_, 8, 1024, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(-kLabels);
    ImGui::SliderInt("Sides", &sprite_directions_, 1, 16, "%d", ImGuiSliderFlags_AlwaysClamp);
}

void App::turntable_controls() {
    const float half = row_width(2);
    int seconds = std::max(1, static_cast<int>(std::lround(turntable_seconds())));
    if (choice("Video", turntable_video_, {half, 0.0f})) {
        turntable_video_ = true;
        turntable_images_ = seconds * kVideoRate;
    }
    ImGui::SameLine();
    if (choice("Images", !turntable_video_, {half, 0.0f})) turntable_video_ = false;
    row_label("Save as");
    ImGui::SetNextItemWidth(-kLabels);
    if (!turntable_video_) ImGui::SliderInt("Count", &turntable_images_, 2, 1000, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    else if (ImGui::SliderInt("Seconds", &seconds, 1, 30, "%d", ImGuiSliderFlags_AlwaysClamp)) turntable_images_ = seconds * kVideoRate;
}

void App::result_actions() {
    if (download_) {
        const OfflineProgress now = download_->progress();
        ImGui::Text("Downloading %s", download_->name().c_str());
        ImGui::ProgressBar(now.done, {-1.0f, 0.0f}, now.status.empty() ? nullptr : now.status.c_str());
        if (ImGui::Button("Cancel##download", {-1.0f, 0.0f})) download_.reset();
    }
    if (exporting_) return export_progress();
    if (engine_ && !renderers_with(*engine_)) return download_controls();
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

void App::result_estimate() {
    const int frames = last_frame(editor_.document()) + 1;
    if (output_ == Output::Animation && frames == 1) return ImGui::TextDisabled("Nothing is animated in this scene");
    const Vec3i size = output_ == Output::Sprites ? Vec3i{sprite_size_, sprite_size_, 1} : Vec3i{image_width_, image_height_, 1};
    const int count = output_ == Output::Turntable ? turntable_images_ : (output_ == Output::Animation ? frames : (output_ == Output::Sprites ? frames * sprite_directions_ : 1));
    std::string text = count == 1 ? "1 image" : std::to_string(count) + " images";
    // Nobody knows how long another renderer takes before it has made one.
    if (!engine_) text += ", about " + duration_text(live_.seconds_for(size, max_samples_) * count);
    ImGui::TextDisabled("%s", text.c_str());
}

void App::look_controls() {
    RenderSettings s = render_settings_from(editor_.document().render_objects);
    const auto track = [&](bool changed) {
        if (changed) editor_.set_draft(document_with(s));
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    };
    const auto once = [&](bool changed) {
        if (changed) editor_.apply(document_with(s));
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
            if (ImGui::Button(renderer_.has_sky_image() ? "Replace image..." : "Choose image...", {-1.0f, 0.0f})) load_dialog({"HDR image", "hdr"});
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
        const bool changed = ImGui::Combo("Behind", &backdrop, "Sky\0Color\0Transparent\0");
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
        ImGui::SliderInt("Samples", &max_samples_, 1, 8192, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
        ImGui::Checkbox("Denoise", &denoise_);
    }
    end_groups();
}

void App::camera_controls() {
    int projection = static_cast<int>(camera_.projection);
    ImGui::SetNextItemWidth(-kLabels);
    if (ImGui::Combo("Projection", &projection, "Perspective\0Orthographic\0Isometric\0Panorama\0")) camera_.projection = static_cast<Projection>(projection);
    const float width = column_width(5);
    for (int slot = 1; slot <= 10; ++slot) {
        const int id = slot % 10;
        if (slot % 5 != 1) ImGui::SameLine();
        const bool filled = stored_view(id).has_value();
        if (choice((std::to_string(id) + "##view").c_str(), filled, {width, 0.0f})) {
            if (ImGui::GetIO().KeyShift || !filled) store_view(id);
            else recall_view(id);
        }
        ImGui::SetItemTooltip(filled ? "Go to this view. Shift+click replaces it" : "Store the current view here");
    }
}

void App::renderer_choice() {
    const auto folder = engine_ ? renderers_with(*engine_) : std::nullopt;
    ImGui::SetNextItemWidth(-kLabels);
    if (ImGui::BeginCombo("Renderer", engine_ ? engine_->name : "Voxeler")) {
        if (ImGui::Selectable("Voxeler", !engine_)) engine_ = nullptr;
        for (const OfflineEngine& e : offline_engines()) {
            if (ImGui::Selectable(e.name, engine_ == &e)) engine_ = &e;
            ImGui::SetItemTooltip("%s %s", e.origin, e.limits);
            if (renderers_with(e)) continue;
            ImGui::SameLine();
            ImGui::TextDisabled("not downloaded");
        }
        ImGui::EndCombo();
    }
    if (!engine_) return;
    ImGui::SetItemTooltip("%s", engine_->limits);
    if (folder != host_.renderer_folders().front()) return;
    ImGui::SameLine();
    ImGui::BeginDisabled(download_.has_value());
    if (icon_button(Icon::Trash, "Remove this renderer", ImGui::GetContentRegionAvail().x)) ImGui::OpenPopup("Remove renderer");
    ImGui::EndDisabled();
    remove_dialog();
}

void App::download_controls() {
    if (!renderer_part(engine_->part)) return ImGui::TextWrapped("%s is not available for this system yet.", engine_->name);
    if (download_) return;
    uint64_t bytes = 0;
    for (const RendererPart& part : missing_parts(*engine_)) bytes += part.bytes;
    if (ImGui::Button(("Download (" + std::to_string((bytes + 500000) / 1000000) + " MB)###download").c_str(), {-1.0f, 0.0f})) start_download(*engine_);
    ImGui::SetItemTooltip("From github.com and pythonhosted.org. Only this download goes online, and nothing about you or your scene is sent");
    ImGui::TextWrapped("%s %s", engine_->origin, engine_->limits);
}

void App::remove_dialog() {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal("Remove renderer", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::Text("Remove %s from this computer? It can be downloaded again.", engine_->name);
    if (ImGui::Button("Remove", {110.0f, 0.0f})) {
        ImGui::CloseCurrentPopup();
        remove_renderer(*engine_);
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep", {110.0f, 0.0f}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void App::export_progress() {
    const ImageExport& job = *exporting_;
    const float part = offline_ ? offline_->progress().done : static_cast<float>(job.picture.samples()) / static_cast<float>(job.samples);
    const float done = (static_cast<float>(job.done) + part) / static_cast<float>(job.shots.size());
    ImGui::ProgressBar(done, {-1.0f, 0.0f});
    if (icon_choice(Icon::Stop, "Cancel", false, ImGui::GetContentRegionAvail().x)) return stop_export();
    std::string text = "Image " + std::to_string(job.done + 1) + " of " + std::to_string(job.shots.size());
    if (done > 0.02f) text += ", " + duration_text(job.spent * (1.0 - done) / done) + " left";
    ImGui::TextDisabled("%s", text.c_str());
}

}  // namespace vxl
