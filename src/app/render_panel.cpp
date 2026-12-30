#include <algorithm>
#include <cstdio>

#include "app.hpp"
#include "core/paths.hpp"
#include "widgets.hpp"

namespace vxl {

void App::render_inspector() {
    RenderSettings s = render_settings_from(editor_.document().render_objects);
    const auto with_edit = [&] {
        Document doc = editor_.document();
        doc.render_objects = with_render_settings(doc.render_objects, s);
        return doc;
    };
    const auto track = [&](bool changed) {
        if (changed) editor_.set_draft(with_edit());
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    };
    const auto once = [&](bool changed) {
        if (changed) editor_.apply(with_edit());
    };
    const auto slider = [&](const char* label, float& value, float low, float high, ImGuiSliderFlags flags = 0) {
        ImGui::SetNextItemWidth(-90.0f);
        track(ImGui::SliderFloat(label, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp | flags));
    };
    const auto count = [&](const char* label, int& value, int low, int high) {
        ImGui::SetNextItemWidth(-90.0f);
        track(ImGui::SliderInt(label, &value, low, high, "%d", ImGuiSliderFlags_AlwaysClamp));
    };
    const auto color = [&](const char* label, Vec3f& value) {
        ImGui::SetNextItemWidth(-90.0f);
        track(ImGui::ColorEdit3(label, &value.x, ImGuiColorEditFlags_DisplayHex));
    };
    if (!begin_groups(230.0f)) return;
    next_group();
    if (section("Renderer", true)) renderer_controls();
    next_group();
    if (section("Sun", true)) {
        slider("Brightness##sun", s.sun_intensity, 0.0f, 5.0f);
        slider("Height##sun", s.sun_elevation, -10.0f, 90.0f);
        slider("Direction", s.sun_azimuth, 0.0f, 360.0f);
        slider("Softness", s.sun_size, 0.0f, 1.0f);
        color("Color##sun", s.sun_color);
        once(ImGui::Checkbox("Show disk", &s.sun_disk));
    }
    next_group();
    if (section("Sky", true)) {
        int sky = static_cast<int>(s.sky);
        ImGui::SetNextItemWidth(-90.0f);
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
    if (section("Fog", true)) {
        slider("Amount##fog", s.fog, 0.0f, 1.0f);
        if (s.fog > 0.0f) {
            color("Color##fog", s.fog_color);
            slider("Height##fog", s.fog_height, 0.01f, 10.0f, ImGuiSliderFlags_Logarithmic);
            slider("Glow##fog", s.fog_forward, -0.9f, 0.9f);
            count("Scattering", s.scatter_bounces, 1, 32);
        }
    }
    next_group();
    if (section("Bloom", true)) {
        slider("Size##bloom", s.bloom_size, 0.0f, 1.0f);
        if (s.bloom_size > 0.0f) {
            slider("Strength##bloom", s.bloom_mix, 0.0f, 1.0f);
            slider("Threshold", s.bloom_threshold, 0.0f, 10.0f);
            slider("Stretch", s.bloom_stretch, 0.0f, 3.0f);
        }
    }
    next_group();
    if (section("Backdrop", true)) {
        once(ImGui::Checkbox("Ground", &s.ground));
        if (s.ground) color("Color##ground", s.ground_color);
        int backdrop = static_cast<int>(s.backdrop);
        ImGui::SetNextItemWidth(-90.0f);
        const bool changed = ImGui::Combo("Behind", &backdrop, "Sky\0Color\0Transparent\0");
        s.backdrop = static_cast<Backdrop>(backdrop);
        once(changed);
        if (s.backdrop == Backdrop::Color) color("Color##backdrop", s.backdrop_color);
    }
    next_group();
    if (section("Lines", true)) {
        once(ImGui::Checkbox("Edges", &s.show_edges));
        if (s.show_edges) {
            slider("Width##edges", s.edge_width, 0.01f, 0.5f);
            color("Color##edges", s.edge_color);
        }
        once(ImGui::Checkbox("Grid", &s.show_grid));
        if (s.show_grid) {
            slider("Width##grid", s.grid_width, 0.005f, 0.25f);
            int spacing = static_cast<int>(s.grid_spacing);
            ImGui::SetNextItemWidth(-90.0f);
            const bool spaced = ImGui::SliderInt("Spacing", &spacing, 1, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
            s.grid_spacing = static_cast<float>(spacing);
            track(spaced);
            color("Color##grid", s.grid_color);
        }
    }
    next_group();
    if (section("Camera", true)) {
        camera_controls();
        slider("View angle", s.field_of_view, 5.0f, 120.0f);
        slider("Blur", s.aperture, 0.0f, 8.0f);
        if (s.aperture > 0.0f) {
            count("Blades", s.blades, 0, 12);
            if (s.blades > 2) slider("Blade turn", s.blade_rotation, 0.0f, 1.0f);
        }
    }
    next_group();
    if (section("Film", true)) {
        slider("Exposure", s.exposure, 0.05f, 10.0f, ImGuiSliderFlags_Logarithmic);
        slider("Vignette", s.vignette, 0.0f, 1.0f);
        slider("Gamma", s.gamma, 1.0f, 3.0f);
        once(ImGui::Checkbox("Filmic", &s.filmic));
    }
    next_group();
    if (section("Quality", true)) {
        count("Bounces", s.bounces, 1, 16);
        ImGui::SetNextItemWidth(-90.0f);
        ImGui::SliderInt("Samples", &max_samples_, 1, 8192, "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
        ImGui::Checkbox("Denoise", &denoise_);
    }
    next_group();
    if (section("Save", true)) image_controls();
    end_groups();
}

void App::camera_controls() {
    int projection = static_cast<int>(camera_.projection);
    ImGui::SetNextItemWidth(-90.0f);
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

void App::renderer_controls() {
    const std::span<const OfflineEngine> engines = offline_engines();
    ImGui::BeginDisabled(exporting_.has_value());
    const float width = column_width(2);
    if (choice("Voxeler", !engine_, {width, 0.0f})) engine_ = nullptr;
    for (size_t i = 0; i < engines.size(); ++i) {
        if (i % 2 == 0) ImGui::SameLine();
        if (choice(engines[i].name, engine_ == &engines[i], {width, 0.0f})) engine_ = &engines[i];
    }
    ImGui::EndDisabled();
    if (download_) {
        const OfflineProgress now = download_->progress();
        ImGui::Text("Downloading %s", download_->name().c_str());
        ImGui::ProgressBar(now.done, {-1.0f, 0.0f}, now.status.empty() ? nullptr : now.status.c_str());
        if (ImGui::Button("Cancel##download", {-1.0f, 0.0f})) download_.reset();
    }
    if (!engine_) return;
    if (exporting_) return export_progress();
    const auto folder = renderers_with(*engine_);
    if (!folder) return download_controls();
    const bool removable = *folder == host_.renderer_folders().front();
    if (ImGui::Button("Render now", {removable ? width : -1.0f, 0.0f})) render_offline();
    ImGui::SetItemTooltip("Makes the picture and shows it here. Size and samples are set below");
    if (removable) {
        ImGui::SameLine();
        ImGui::BeginDisabled(download_.has_value());
        if (ImGui::Button("Remove...", {width, 0.0f})) ImGui::OpenPopup("Remove renderer");
        ImGui::EndDisabled();
        remove_dialog();
    }
    ImGui::TextWrapped("%s", engine_->limits);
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
    const float part = offline_ ? offline_->progress().done : static_cast<float>(exporting_->picture.samples()) / static_cast<float>(exporting_->samples);
    ImGui::ProgressBar((static_cast<float>(exporting_->done) + part) / static_cast<float>(exporting_->shots.size()), {-1.0f, 0.0f});
    if (ImGui::Button("Cancel", {-1.0f, 0.0f})) stop_export();
}

void App::image_controls() {
    if (exporting_ && !exporting_->engine) return export_progress();
    ImGui::BeginDisabled(exporting_.has_value());
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::InputInt("Width##image", &image_width_, 0);
    ImGui::SetNextItemWidth(-90.0f);
    ImGui::InputInt("Height##image", &image_height_, 0);
    image_width_ = std::clamp(image_width_, 1, 8192);
    image_height_ = std::clamp(image_height_, 1, 8192);
    if (ImGui::Button("Save image...", {-1.0f, 0.0f})) export_image();
    const float half = column_width(2);
    ImGui::SetNextItemWidth(half);
    ImGui::DragInt("##turntable", &turntable_frames_, 0.5f, 2, 1000, "%d images", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Turntable...", {half, 0.0f})) export_turntable();
    ImGui::SetItemTooltip("One full turn, as numbered images in a new folder");
    ImGui::BeginDisabled(last_frame(editor_.document()) == 0);
    if (ImGui::Button("Animation...", {-1.0f, 0.0f})) export_animation();
    ImGui::EndDisabled();
    ImGui::SetNextItemWidth(half);
    ImGui::DragInt("##sprite", &sprite_size_, 0.5f, 8, 1024, "%d pixels", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(half);
    ImGui::DragInt("##directions", &sprite_directions_, 0.05f, 1, 16, "%d sides", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::Button("Sprite sheet...", {-1.0f, 0.0f})) export_sprites();
    ImGui::SetItemTooltip("Transparent. One row per side, one column per animation frame");
    ImGui::EndDisabled();
}

}  // namespace vxl
