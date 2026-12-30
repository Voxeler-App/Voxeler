#include <algorithm>
#include <cmath>
#include <utility>

#include "app.hpp"
#include "core/paths.hpp"
#include "widgets.hpp"

namespace vxl {
namespace {

constexpr ImVec4 kProblem{0.98f, 0.55f, 0.45f, 1.0f};

bool edit_text(const char* label, std::string& text, ImVec2 size) {
    const auto grow = [](ImGuiInputTextCallbackData* data) {
        if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
            auto& target = *static_cast<std::string*>(data->UserData);
            target.resize(static_cast<size_t>(data->BufTextLen));
            data->Buf = target.data();
        }
        return 0;
    };
    return ImGui::InputTextMultiline(label, text.data(), text.capacity() + 1, size, ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AllowTabInput, grow, &text);
}

// Seen from the front right and above, nearest voxels last.
std::vector<StampFace> stamp_faces(const VoxelModel& pattern, const Palette& palette, ImVec2 area) {
    constexpr int kMostCells = 40;
    constexpr float kWide = 0.866f, kSlope = 0.5f;
    const Vec3i full = pattern.size();
    const int step = (std::max({full.x, full.y, full.z}) + kMostCells - 1) / kMostCells;
    const Vec3i size = (full + Vec3i{step - 1, step - 1, step - 1}) / step;
    const auto cell = [&](Vec3i p) { return pattern.get(p * step); };
    const Vec3f s = to_float(size);
    const float scale = std::min({area.x / ((s.x + s.y) * kWide), area.y / ((s.x + s.y) * kSlope + s.z), 14.0f});
    const ImVec2 corner{(area.x - (s.x + s.y) * kWide * scale) * 0.5f, (area.y + (s.y * kSlope + s.z - s.x * kSlope) * scale) * 0.5f};
    const auto at = [&](Vec3i p) {
        const Vec3f v = to_float(p);
        return ImVec2{corner.x + (v.x + v.y) * kWide * scale, corner.y + ((v.x - v.y) * kSlope - v.z) * scale};
    };
    std::vector<StampFace> out;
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

void draw_faces(std::span<const StampFace> faces, ImVec2 area) {
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::Dummy(area);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    for (const StampFace& f : faces) {
        const auto& p = f.corners;
        draw->PrimReserve(6, 4);
        draw->PrimQuadUV({o.x + p[0].x, o.y + p[0].y}, {o.x + p[1].x, o.y + p[1].y}, {o.x + p[2].x, o.y + p[2].y}, {o.x + p[3].x, o.y + p[3].y}, uv, uv, uv, uv, f.color);
    }
}

}  // namespace

void App::stamp_controls() {
    BrushSettings& b = editor_.brush;
    ImGui::SeparatorText("Stamp");
    const float half = column_width(2);
    if (choice("2D", b.stamp_kind == StampKind::Flat, {half, 0.0f})) b.stamp_kind = StampKind::Flat;
    ImGui::SetItemTooltip("Draw it right here. White places the current color");
    ImGui::SameLine();
    if (choice("3D", b.stamp_kind == StampKind::Solid, {half, 0.0f})) b.stamp_kind = StampKind::Solid;
    ImGui::SetItemTooltip("Voxels taken from the scene or a file");
    if (b.stamp_kind == StampKind::Flat) flat_stamp_controls();
    else solid_stamp_controls();
}

void App::flat_stamp_controls() {
    FlatStamp& stamp = editor_.brush.flat;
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

void App::solid_stamp_controls() {
    BrushSettings& b = editor_.brush;
    if (b.pattern) {
        const ImVec2 area{ImGui::GetContentRegionAvail().x, 130.0f};
        const Palette& palette = editor_.document().palette;
        if (stamp_picture_.pattern != b.pattern || stamp_picture_.palette != palette || stamp_picture_.width != area.x) stamp_picture_ = {b.pattern, palette, area.x, stamp_faces(*b.pattern, palette, area)};
        draw_faces(stamp_picture_.faces, area);
        const Vec3i s = b.pattern->size();
        ImGui::TextDisabled("%d x %d x %d", s.x, s.y, s.z);
    } else {
        ImGui::TextWrapped("Take one from the scene, or open a .vox file.");
    }
    const float half = column_width(2);
    ImGui::BeginDisabled(editor_.active_node() < 0);
    if (ImGui::Button("Take", {half, 0.0f})) editor_.take_pattern();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Use the selected voxels, or the whole object");
    ImGui::SameLine();
    if (ImGui::Button("Open...##pattern", {half, 0.0f}))
        if (const auto path = host_.choose_open({"Voxel model", "vox"})) open_pattern(*path);
    if (b.tool == Tool::Stamp) {
        ImGui::Checkbox("Follow surface", &b.turn_stamp);
        ImGui::SetItemTooltip("Stand it on the side you click");
    }
}

void App::script_controls() {
    BrushSettings& b = editor_.brush;
    ImGui::SeparatorText("Script");
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##script", script_name_.c_str())) {
        for (const NamedScript& s : script_library())
            if (ImGui::Selectable(s.name.c_str(), s.name == script_name_)) use_script(s.name, s.source);
        ImGui::EndCombo();
    }
    const float half = column_width(2);
    if (ImGui::Button("Edit##script", {half, 0.0f})) script_open_ = !script_open_;
    ImGui::SameLine();
    if (ImGui::Button("Open...##script", {half, 0.0f})) load_dialog({"Voxeler script", "vxscript"});
    if (!script_error_.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kProblem, "%s", script_error_.c_str());
        ImGui::PopTextWrapPos();
    }
    if (!b.script) return;
    for (size_t i = 0; i < b.script->arguments.size(); ++i) {
        const ScriptArgument& a = b.script->arguments[i];
        ImGui::SetNextItemWidth(-60.0f);
        ImGui::SliderFloat(a.name.c_str(), &b.script_values[i], a.low, a.high, a.whole ? "%.0f" : "%.2f", ImGuiSliderFlags_AlwaysClamp);
    }
    ImGui::BeginDisabled(editor_.active_node() < 0 || !script_error_.empty());
    if (ImGui::Button(editor_.has_selection() ? "Run on selection" : "Run on object", {-1.0f, 0.0f})) editor_.run_script_on_model();
    ImGui::SetNextItemWidth(half);
    ImGui::DragInt("##frames", &script_frames_, 0.2f, 1, 240, "%d frames", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Animate", {half, 0.0f})) editor_.run_script_on_frames(script_frames_);
    ImGui::SetItemTooltip("Runs once per frame and stores each result as a voxel key");
    ImGui::EndDisabled();
}

void App::script_window() {
    if (!script_open_ || editor_.mode != Mode::Sculpt) return;
    const ImVec2 size = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowPos({size.x * 0.5f - 280.0f, 60.0f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({520.0f, 420.0f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin(("Script: " + script_name_ + "###script window").c_str(), &script_open_, ImGuiWindowFlags_NoCollapse)) {
        const float below = ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing() * 5.0f;
        if (edit_text("##source", script_source_, {-1.0f, -below})) compile_current_script();
        if (script_error_.empty()) ImGui::TextDisabled("Ready");
        else ImGui::TextColored(kProblem, "%s", script_error_.c_str());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("x y z  sx sy sz  color old frame pi  |  %s", kScriptFunctions);
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Save as...##script")) save_script();
    }
    ImGui::End();
}

}  // namespace vxl
