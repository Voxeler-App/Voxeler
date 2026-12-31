#include "game_window.hpp"

#include <algorithm>

#include "widgets.hpp"

namespace vxl {
namespace {

constexpr float kPicture = 480.0f, kSettings = 300.0f;

std::string grouped(size_t n) {
    std::string text = std::to_string(n);
    for (auto i = static_cast<std::ptrdiff_t>(text.size()) - 3; i > 0; i -= 3) text.insert(static_cast<size_t>(i), ",");
    return text;
}

// One labeled row of buttons, one of them lit.
template <typename T, size_t N>
void choices(const char* title, const std::array<std::pair<const char*, T>, N>& entries, T& value) {
    ImGui::TextUnformatted(title);
    const float width = column_width(static_cast<int>(N));
    for (size_t i = 0; i < N; ++i) {
        if (i > 0) ImGui::SameLine();
        if (choice(entries[i].first, value == entries[i].second, {width, 0.0f})) value = entries[i].second;
    }
}

}  // namespace

void GameWindow::open(const Document& doc, int frame) {
    doc_ = doc;
    frame_ = frame;
    open_ = true;
    asked_.reset();
    made_.reset();
}

void GameWindow::take_in() {
    std::optional<Made> made;
    std::string problem;
    try {
        made = making_.get();
    } catch (const std::exception& e) {
        problem = e.what();
    }
    if (stop_) return;
    made_ = std::move(made);
    problem_ = problem;
    drawn_.reset();
    view_.level = std::min(view_.level, static_cast<size_t>(asked_->levels) - 1);
    view_.frame = made_ ? std::min(view_.frame, made_->model.frames - 1) : 0;
}

void GameWindow::keep_up() {
    if (!open_) return;
    if (making_.valid()) {
        if (asked_ != options_) stop_ = true;
        if (making_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        take_in();
    }
    if (asked_ == options_) return;
    asked_ = options_;
    stop_ = false;
    making_ = std::async(std::launch::async, [doc = doc_, frame = frame_, options = options_, &stop = stop_] {
        GameModel model = game_model(doc, frame, options, stop);
        GameTextures textures = textures_of(model, doc.palette, *doc.materials);
        return Made{std::move(model), std::move(textures)};
    });
}

void GameWindow::picture(UiBackend& ui, float size) {
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##picture", {size, size});
    if (ImGui::IsItemActive()) {
        const ImVec2 drag = ImGui::GetIO().MouseDelta;
        view_.turn -= drag.x * 0.01f;
        view_.tilt = std::clamp(view_.tilt + drag.y * 0.01f, -1.5f, 1.5f);
    }
    if (ImGui::IsItemHovered()) view_.zoom = std::clamp(view_.zoom * (1.0f + 0.1f * ImGui::GetIO().MouseWheel), 0.5f, 20.0f);
    ImGui::GetWindowDrawList()->AddRectFilled(corner, {corner.x + size, corner.y + size}, ImGui::GetColorU32(ImGuiCol_FrameBg), 4.0f);
    if (!made_) return;
    const Drawn wanted{view_, static_cast<int>(size * ImGui::GetIO().DisplayFramebufferScale.x)};
    if (drawn_ != wanted) {
        // Before it can fail, so that this is reported once.
        drawn_ = wanted;
        const Image image = preview_of(made_->model, made_->textures.color, view_, wanted.size, wanted.size);
        if (!texture_ || texture_->desc().size.x != wanted.size) texture_ = device_.create_texture({{wanted.size, wanted.size, 1}, gpu::Format::RGBA8});
        device_.upload_all(texture_, std::as_bytes(std::span(image.pixels)));
    }
    if (texture_) ImGui::GetWindowDrawList()->AddImage(ui.show(texture_), corner, {corner.x + size, corner.y + size});
}

void GameWindow::settings() {
    ImGui::TextUnformatted("Detail");
    float detail = options_.detail * 100.0f;
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##detail", &detail, 1.0f, 100.0f, detail >= 100.0f ? "Exact shape" : "%.0f%% of the triangles", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic)) options_.detail = detail / 100.0f;
    ImGui::SetItemTooltip("Exact already leaves out every triangle the shape does not need. Below that, small steps turn into slopes");
    ImGui::TextUnformatted("Levels of detail");
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderInt("##levels", &options_.levels, 1, 5, options_.levels == 1 ? "Only one" : "%d, each half of the last", ImGuiSliderFlags_AlwaysClamp);
    choices("Texture pixels per voxel", std::array{std::pair{"1##texels", 1}, std::pair{"2##texels", 2}, std::pair{"4##texels", 4}, std::pair{"8##texels", 8}}, options_.texels);
    choices("Objects", std::array{std::pair{"One mesh", false}, std::pair{"Separate", true}}, options_.separate);
    ImGui::SetItemTooltip("Copies of an object share one mesh");
    if (last_frame(doc_) > 0) {
        choices("Animation", std::array{std::pair{"This frame", false}, std::pair{"All frames", true}}, options_.animated);
        ImGui::SetItemTooltip("Objects move in steps, as in the scene, and voxels that change get a mesh for each of their looks. Only for GLB");
    }
    choices("Pivot", std::array{std::pair{"Feet", Pivot::Feet}, std::pair{"Center##pivot", Pivot::Center}, std::pair{"Scene", Pivot::Scene}}, pivot_);
    ImGui::TextUnformatted("Size of a voxel");
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::DragFloat("##voxel", &voxel_size_, 0.001f, 0.001f, 100.0f, "%.3f m", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
}

void GameWindow::results() {
    if (!problem_.empty()) return ImGui::TextWrapped("%s", problem_.c_str());
    if (!made_) return ImGui::TextUnformatted("Working...");
    const GameModel& m = made_->model;
    const size_t levels = m.objects.front().levels.size();
    const float width = column_width(static_cast<int>(levels));
    for (size_t level = 0; level < levels && levels > 1; ++level) {
        if (level > 0) ImGui::SameLine();
        if (choice(("LOD " + std::to_string(level)).c_str(), view_.level == level, {width, 0.0f})) view_.level = level;
    }
    ImGui::Text("%s triangles", grouped(triangles_of(m, view_.level, view_.frame)).c_str());
    ImGui::Text("%s without merging", grouped(plain_triangles_of(m, view_.frame)).c_str());
    if (m.frames > 1) ImGui::Text("%d frames, %d per second", m.frames, m.rate);
    ImGui::Text("%d x %d texture%s", m.width, m.height, making_.valid() ? ", updating..." : "");
}

GameWindow::Save GameWindow::draw(UiBackend& ui) {
    Save save = Save::None;
    ImGui::BeginGroup();
    picture(ui, kPicture);
    ImGui::Checkbox("Show triangles", &view_.wires);
    if (made_ && made_->model.frames > 1) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(kPicture - (ImGui::GetCursorPosX() - ImGui::GetWindowContentRegionMin().x));
        ImGui::SliderInt("##game frame", &view_.frame, 0, made_->model.frames - 1, "Frame %d", ImGuiSliderFlags_AlwaysClamp);
    }
    ImGui::EndGroup();
    ImGui::SameLine();
    ImGui::BeginChild("settings", {kSettings, kPicture + ImGui::GetFrameHeightWithSpacing()});
    settings();
    ImGui::Separator();
    results();
    const float width = column_width(2);
    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), ImGui::GetWindowHeight() - 2.0f * ImGui::GetFrameHeightWithSpacing()));
    ImGui::BeginDisabled(!made_ || making_.valid());
    if (ImGui::Button("Save GLB...", {width, 0.0f})) save = Save::Glb;
    ImGui::SetItemTooltip("One file with everything. For Unreal, Godot, Blender and the web, and for Unity with its glTFast package");
    ImGui::SameLine();
    ImGui::BeginDisabled(made_ && made_->model.frames > 1);
    if (ImGui::Button("Save OBJ...", {width, 0.0f})) save = Save::Obj;
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("For any other program. Pictures lie next to it, without metal and roughness");
    ImGui::EndDisabled();
    if (ImGui::Button("Close", {-1.0f, 0.0f}) || (ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::IsAnyItemActive())) {
        open_ = false;
        stop_ = true;
        made_.reset();
        doc_ = {};
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndChild();
    return save;
}

}  // namespace vxl
