#include <algorithm>
#include <cmath>

#include "app.hpp"
#include "core/material.hpp"
#include "widgets.hpp"

namespace vxl {

// Side by side in a flat panel, one below the other in a tall one. There the details come last, or the palette would move with their length.
void App::color_panel() {
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const float hue_bar = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
    if (area.x > std::max(area.y, 480.0f)) {
        color_picker(std::min(area.y + hue_bar, area.x * 0.3f));
        ImGui::SameLine(0.0f, 14.0f);
        if (ImGui::BeginChild("color details", {180.0f, area.y})) guarded_ui([&] { color_details(); });
        ImGui::EndChild();
        ImGui::SameLine(0.0f, 14.0f);
        palette({ImGui::GetContentRegionAvail().x, area.y});
    } else {
        const float height = std::max(area.y * 0.35f, 100.0f);
        color_picker(std::min(area.x, height + hue_bar));
        palette({area.x, height});
        color_details();
    }
}

void App::edit_color(const ImVec4& rgb) {
    const auto channel = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    Document doc = editor_.document();
    Rgba& c = doc.palette[editor_.brush.color];
    c = {channel(rgb.x), channel(rgb.y), channel(rgb.z), c.a == 0 ? uint8_t{255} : c.a};
    editor_.set_draft(std::move(doc));
}

void App::color_picker(float width) {
    ImVec4 rgb = to_imgui(editor_.document().palette[editor_.brush.color]);
    ImGui::SetNextItemWidth(width);
    if (ImGui::ColorPicker3("##color", &rgb.x, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoInputs)) edit_color(rgb);
    if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
}

void App::color_details() {
    const uint8_t index = editor_.brush.color;
    ImGui::TextDisabled("Color %d", index);
    ImVec4 rgb = to_imgui(editor_.document().palette[index]);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::ColorEdit3("##hex", &rgb.x, ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoPicker)) edit_color(rgb);
    if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();

    Material m = material_from((*editor_.document().materials)[index]);
    const auto with_edit = [&] {
        Document doc = editor_.document();
        Materials materials = *doc.materials;
        materials[index] = with_material(materials[index], m);
        doc.materials = std::make_shared<Materials>(std::move(materials));
        return doc;
    };
    constexpr std::array<Icon, 6> kIcons{Icon::Matte, Icon::Plastic, Icon::Metal, Icon::Glass, Icon::Wax, Icon::Light};
    static_assert(kIcons.size() == kReadyMaterials.size());
    const float tile = column_width(3);
    for (size_t i = 0; i < kReadyMaterials.size(); ++i) {
        if (i % 3 != 0) ImGui::SameLine();
        if (!tool_tile(kIcons[i], kReadyMaterials[i].name, m.kind == kReadyMaterials[i].material.kind, tile)) continue;
        m = kReadyMaterials[i].material;
        editor_.apply(with_edit());
    }
    const auto slider = [&](const char* label, float& value, float low, float high) {
        ImGui::SetNextItemWidth(-76.0f);
        if (ImGui::SliderFloat(label, &value, low, high, "%.2f", ImGuiSliderFlags_AlwaysClamp)) editor_.set_draft(with_edit());
        if (ImGui::IsItemDeactivatedAfterEdit()) editor_.commit_draft();
    };
    if (m.kind != MaterialKind::Diffuse && m.kind != MaterialKind::Emissive) slider("Roughness", m.roughness, 0.0f, 1.0f);
    if (m.kind == MaterialKind::Metal) slider("Metallic", m.metalness, 0.0f, 1.0f);
    if (m.kind == MaterialKind::Glass) {
        slider("Clarity", m.transparency, 0.0f, 1.0f);
        slider("Tint", m.density, 0.0f, 1.0f);
    }
    if (m.kind == MaterialKind::Wax) slider("Thickness", m.density, 0.01f, 1.0f);
    if (m.kind == MaterialKind::Glass || m.kind == MaterialKind::Plastic || m.kind == MaterialKind::Wax) slider("Refraction", m.refraction, 1.0f, 3.0f);
    if (m.kind == MaterialKind::Emissive) {
        slider("Strength", m.emission, 0.0f, 1.0f);
        slider("Power", m.power, 0.0f, 4.0f);
    }
}

void App::palette(ImVec2 area) {
    // Ramps come in eights, so rows hold whole ramps, as many as make the squares largest.
    int columns = 8;
    float cell = 0.0f;
    for (int c = 8; c <= 64; c += 8) {
        const float fit = std::floor(std::min(area.x / static_cast<float>(c), area.y / static_cast<float>((255 + c - 1) / c)));
        if (fit > cell) cell = fit, columns = c;
    }
    if (cell < 4.0f) return;
    const int rows = (255 + columns - 1) / columns;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const auto pointed = [&] {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const int column = std::clamp(static_cast<int>((mouse.x - origin.x) / cell), 0, columns - 1), row = std::clamp(static_cast<int>((mouse.y - origin.y) / cell), 0, rows - 1);
        return static_cast<uint8_t>(std::min(row * columns + column + 1, 255));
    };
    ImGui::InvisibleButton("swatches", {cell * static_cast<float>(columns), cell * static_cast<float>(rows)});
    if (ImGui::IsItemActive() && ImGui::IsItemHovered()) editor_.brush.color = pointed();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        swatch_ = pointed();
        ImGui::OpenPopup("swatch menu");
    }
    swatch_menu();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const auto corner = [&](int i) { return ImVec2{origin.x + static_cast<float>((i - 1) % columns) * cell, origin.y + static_cast<float>((i - 1) / columns) * cell}; };
    for (int i = 1; i < 256; ++i) {
        const ImVec2 p = corner(i);
        draw->AddRectFilled(p, {p.x + cell - 1.0f, p.y + cell - 1.0f}, ImGui::ColorConvertFloat4ToU32(to_imgui(editor_.document().palette[static_cast<size_t>(i)])));
        const Dict& material = (*editor_.document().materials)[static_cast<size_t>(i)];
        if (const auto type = material.find("_type"); type != material.end() && type->second != "_diffuse") draw->AddCircleFilled({p.x + cell - 5.0f, p.y + 4.5f}, 2.2f, IM_COL32(255, 255, 255, 220));
    }
    const ImVec2 p = corner(editor_.brush.color);
    draw->AddRect({p.x - 1.0f, p.y - 1.0f}, {p.x + cell, p.y + cell}, IM_COL32(20, 20, 24, 255), 3.0f, 4.0f);
    draw->AddRect({p.x - 1.0f, p.y - 1.0f}, {p.x + cell, p.y + cell}, IM_COL32(255, 214, 140, 255), 3.0f, 2.0f);
}

void App::swatch_menu() {
    if (!ImGui::BeginPopup("swatch menu")) return;
    const uint8_t color = editor_.brush.color;
    ImGui::TextDisabled("Color %d with color %d", swatch_, color);
    ImGui::BeginDisabled(swatch_ == color);
    if (ImGui::MenuItem("Blend between")) apply_palette(with_ramp(editor_.document().palette, color, swatch_));
    if (ImGui::MenuItem("Swap places")) editor_.apply(with_swapped_colors(editor_.document(), color, swatch_));
    if (ImGui::MenuItem("Replace in object", nullptr, false, editor_.active_node() >= 0)) editor_.edit_model(recolored(editor_.model(), swatch_, color));
    ImGui::EndDisabled();
    if (ImGui::MenuItem("Select voxels", nullptr, false, editor_.active_node() >= 0)) editor_.select(color_marks(editor_.model(), swatch_), Combine::Replace);
    ImGui::EndPopup();
}

}  // namespace vxl
