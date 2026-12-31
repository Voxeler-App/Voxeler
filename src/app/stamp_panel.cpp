#include "stamp_panel.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/colors.hpp"
#include "core/edit_ops.hpp"
#include "core/vox_io.hpp"
#include "core/vxlr_io.hpp"
#include "save_target.hpp"
#include "widgets.hpp"

namespace vxl {
namespace {

// Seen from the front right and above, nearest voxels last.
std::vector<StampPanel::Face> stamp_faces(const VoxelModel& stamp, const Palette& palette, ImVec2 area) {
    constexpr int kMostCells = 40;
    constexpr float kWide = 0.866f, kSlope = 0.5f;
    const Vec3i full = stamp.size();
    const int step = (std::max({full.x, full.y, full.z}) + kMostCells - 1) / kMostCells;
    const Vec3i size = (full + Vec3i{step - 1, step - 1, step - 1}) / step;
    const auto cell = [&](Vec3i p) { return stamp.get(p * step); };
    const Vec3f s = to_float(size);
    const float scale = std::min({area.x / ((s.x + s.y) * kWide), area.y / ((s.x + s.y) * kSlope + s.z), 14.0f});
    const ImVec2 corner{(area.x - (s.x + s.y) * kWide * scale) * 0.5f, (area.y + (s.y * kSlope + s.z - s.x * kSlope) * scale) * 0.5f};
    const auto at = [&](Vec3i p) {
        const Vec3f v = to_float(p);
        return ImVec2{corner.x + (v.x + v.y) * kWide * scale, corner.y + ((v.x - v.y) * kSlope - v.z) * scale};
    };
    std::vector<StampPanel::Face> out;
    const auto side = [&](Rgba c, float light, Vec3i p, Vec3i u, Vec3i v) {
        const auto channel = [&](uint8_t x) { return static_cast<int>(static_cast<float>(x) * light); };
        out.push_back({{at(p), at(p + u), at(p + u + v), at(p + v)}, IM_COL32(channel(c.r), channel(c.g), channel(c.b), 255)});
    };
    constexpr Vec3i x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, toward{1, -1, 1};
    const auto covered = [&](Vec3i p) {
        for (Vec3i q = p + toward; q.x < size.x && q.y >= 0 && q.z < size.z; q = q + toward)
            if (cell(q) != 0) return true;
        return false;
    };
    for (int i = 0; i < size.x; ++i)
        for (int j = size.y - 1; j >= 0; --j)
            for (int k = 0; k < size.z; ++k) {
                const Vec3i p{i, j, k};
                const uint8_t color = cell(p);
                if (color == 0 || covered(p)) continue;
                const Rgba c = palette[color];
                if (cell(p + z) == 0) side(c, 1.0f, p + z, x, y);
                if (cell(p - y) == 0) side(c, 0.8f, p, x, z);
                if (cell(p + x) == 0) side(c, 0.62f, p + x, y, z);
            }
    return out;
}

void draw_faces(std::span<const StampPanel::Face> faces, ImVec2 area) {
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::Dummy(area);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    for (const StampPanel::Face& f : faces) {
        const auto& p = f.corners;
        draw->PrimReserve(6, 4);
        draw->PrimQuadUV({o.x + p[0].x, o.y + p[0].y}, {o.x + p[1].x, o.y + p[1].y}, {o.x + p[2].x, o.y + p[2].y}, {o.x + p[3].x, o.y + p[3].y}, uv, uv, uv, uv, f.color);
    }
}

// The first model of a file, in the closest colors of the current palette.
void open_stamp(Editor& editor, const std::filesystem::path& path) {
    const Document other = read_scene(read_file(path));
    std::array<uint8_t, 256> map{};
    const std::array<bool, 256> used = used_colors(other);
    for (size_t i = 1; i < 256; ++i)
        if (used[i]) map[i] = nearest_color(editor.document().palette, other.palette[i]);
    editor.brush.solid = std::make_shared<VoxelModel>(fitted(remapped(*other.models.front(), map)));
    editor.brush.stamp_kind = StampKind::Solid;
}

}  // namespace

void StampPanel::controls(Editor& editor, platform::Host& host) {
    BrushSettings& b = editor.brush;
    ImGui::SeparatorText("Stamp");
    const float half = column_width(2);
    if (choice("2D", b.stamp_kind == StampKind::Flat, {half, 0.0f})) b.stamp_kind = StampKind::Flat;
    ImGui::SetItemTooltip("Draw it right here. White places the current color");
    ImGui::SameLine();
    if (choice("3D", b.stamp_kind == StampKind::Solid, {half, 0.0f})) b.stamp_kind = StampKind::Solid;
    ImGui::SetItemTooltip("Voxels taken from the scene or a file");
    if (b.stamp_kind == StampKind::Flat) flat_controls(b.flat);
    else solid_controls(editor, host);
}

void StampPanel::flat_controls(FlatStamp& stamp) {
    const ImGuiIO& io = ImGui::GetIO();
    const float side = ImGui::GetContentRegionAvail().x, cell = side / static_cast<float>(stamp.size);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##drawing", {side, side});
    const auto pointed = [&](ImVec2 p) { return std::pair{static_cast<int>(std::floor((p.x - origin.x) / cell)), static_cast<int>(std::floor((p.y - origin.y) / cell))}; };
    if (ImGui::IsItemActivated()) {
        const auto [column, row] = pointed(io.MousePos);
        // The first cell decides, so one drag either draws or clears.
        if (stamp.contains(column, row)) drawing_value_ = stamp.cells[FlatStamp::index(column, row)] ? 0 : 1;
    }
    if (ImGui::IsItemActive()) {
        const ImVec2 moved = ImGui::IsItemActivated() ? ImVec2{} : io.MouseDelta;
        const int steps = 1 + static_cast<int>(std::max(std::abs(moved.x), std::abs(moved.y)) / (cell * 0.5f));
        for (int i = 0; i <= steps; ++i) {
            const float back = 1.0f - static_cast<float>(i) / static_cast<float>(steps);
            const auto [column, row] = pointed({io.MousePos.x - moved.x * back, io.MousePos.y - moved.y * back});
            if (stamp.contains(column, row)) stamp.cells[FlatStamp::index(column, row)] = drawing_value_;
        }
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, {origin.x + side, origin.y + side}, IM_COL32(0, 0, 0, 255));
    for (int row = 0; row < stamp.size; ++row)
        for (int column = 0; column < stamp.size; ++column)
            if (stamp.cells[FlatStamp::index(column, row)])
                draw->AddRectFilled({origin.x + cell * static_cast<float>(column), origin.y + cell * static_cast<float>(row)}, {origin.x + cell * static_cast<float>(column + 1), origin.y + cell * static_cast<float>(row + 1)}, IM_COL32(255, 255, 255, 255));
    for (int i = 0; i <= stamp.size; ++i) {
        const float at = cell * static_cast<float>(i);
        draw->AddLine({origin.x + at, origin.y}, {origin.x + at, origin.y + side}, IM_COL32(110, 115, 128, 150));
        draw->AddLine({origin.x, origin.y + at}, {origin.x + side, origin.y + at}, IM_COL32(110, 115, 128, 150));
    }
    if (ImGui::IsItemHovered())
        if (const auto [column, row] = pointed(io.MousePos); stamp.contains(column, row))
            draw->AddRect({origin.x + cell * static_cast<float>(column), origin.y + cell * static_cast<float>(row)}, {origin.x + cell * static_cast<float>(column + 1), origin.y + cell * static_cast<float>(row + 1)}, IM_COL32(250, 178, 76, 255), 0.0f, 2.0f);

    const float half = column_width(2), third = column_width(3);
    ImGui::SetNextItemWidth(half);
    ImGui::SliderInt("##stamp size", &stamp.size, 1, kMaxStampSize, "Size %d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(half);
    ImGui::SliderInt("##stamp depth", &stamp.depth, 1, kMaxStampSize, "Depth %d", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::Button("Clear##stamp", {third, 0.0f})) stamp.cells.fill(0);
    ImGui::SameLine();
    if (ImGui::Button("Invert", {third, 0.0f})) stamp = inverted(stamp);
    ImGui::SameLine();
    if (ImGui::Button("Turn##stamp", {third, 0.0f})) stamp = turned_clockwise(stamp);
}

void StampPanel::solid_controls(Editor& editor, platform::Host& host) {
    BrushSettings& b = editor.brush;
    if (b.solid) {
        const ImVec2 area{ImGui::GetContentRegionAvail().x, 130.0f};
        const Palette& palette = editor.document().palette;
        if (picture_.solid != b.solid || picture_.palette != palette || picture_.width != area.x) picture_ = {b.solid, palette, area.x, stamp_faces(*b.solid, palette, area)};
        draw_faces(picture_.faces, area);
        const Vec3i s = b.solid->size();
        ImGui::TextDisabled("%d x %d x %d", s.x, s.y, s.z);
    } else {
        ImGui::TextWrapped("Take one from the scene, or open a file.");
    }
    const float half = column_width(2);
    ImGui::BeginDisabled(editor.active_node() < 0);
    if (ImGui::Button("Take", {half, 0.0f})) editor.take_stamp();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Use the selected voxels, or the whole object");
    ImGui::SameLine();
    if (ImGui::Button("Open...##solid", {half, 0.0f}))
        if (const auto path = host.choose_open(kSceneFile)) open_stamp(editor, *path);
    if (b.tool == Tool::Stamp) {
        ImGui::Checkbox("Follow surface", &b.turn_stamp);
        ImGui::SetItemTooltip("Stand it on the side you click");
    }
}

}  // namespace vxl
