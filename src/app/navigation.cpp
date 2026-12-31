#include "navigation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <variant>

#include <imgui_internal.h>

#include "core/errors.hpp"
#include "ui_backend.hpp"

namespace vxl {
namespace {

constexpr float kTurnPerPixel = 0.008f, kZoomPerPixel = 0.005f;
constexpr float kPixelsPerScroll = 10.0f;  // GLFW reports a tenth of what the fingers moved
constexpr double kScrollPause = 0.2;       // seconds that end a movement of the fingers

struct CubeFace {
    const char* name;
    Vec3i side;
    float yaw, pitch;
};
constexpr float kQuarter = std::numbers::pi_v<float> / 2.0f;
constexpr std::array<CubeFace, 6> kFaces{{
    {"TOP", {0, 0, 1}, -kQuarter, kSteepest},
    {"BELOW", {0, 0, -1}, -kQuarter, -kSteepest},
    {"FRONT", {0, -1, 0}, -kQuarter, 0.0f},
    {"BACK", {0, 1, 0}, kQuarter, 0.0f},
    {"RIGHT", {1, 0, 0}, 0.0f, 0.0f},
    {"LEFT", {-1, 0, 0}, 2.0f * kQuarter, 0.0f},
}};

struct ShownFace {
    std::array<ImVec2, 4> corners;
    ImVec2 middle;
    float facing = 0.0f;  // 1 when seen straight on, negative from behind
};

ShownFace shown_face(const CubeFace& face, const CameraFrame& view, ImVec2 middle) {
    constexpr float kHalf = 21.0f;
    const Vec3f right = normalize(view.right), up = normalize(view.up), n = to_float(face.side);
    const Vec3f u = face.side.x != 0 ? Vec3f{0.0f, 1.0f, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f}, v = cross(n, u);
    const auto place = [&](Vec3f p) { return ImVec2{middle.x + dot(p, right) * kHalf, middle.y - dot(p, up) * kHalf}; };
    return {{place(n - u - v), place(n + u - v), place(n + u + v), place(n - u + v)}, place(n), -dot(n, view.forward)};
}

bool contains(const ShownFace& f, ImVec2 p) {
    return f.facing > 0.05f && (ImTriangleContainsPoint(f.corners[0], f.corners[1], f.corners[2], p) || ImTriangleContainsPoint(f.corners[0], f.corners[2], f.corners[3], p));
}

}  // namespace

void ViewControl::load_style(platform::Host& host) {
    const std::string text = host.load_setting("navigation");
    if (text.empty()) return;
    const auto style = std::find_if(kNavigations.begin(), kNavigations.end(), [&](const NavigationInfo& n) { return text == n.name; });
    if (style == kNavigations.end()) throw InvalidArgument("unknown navigation in the settings: " + text);
    style_ = static_cast<Navigation>(style - kNavigations.begin());
}

void ViewControl::style_menu(platform::Host& host) {
    for (size_t i = 0; i < kNavigations.size(); ++i) {
        const Navigation style = static_cast<Navigation>(i);
        if (ImGui::MenuItem((std::string(kNavigations[i].name) + "##navigation").c_str(), nullptr, style_ == style)) {
            style_ = style;
            host.save_setting("navigation", kNavigations[i].name);
        }
        ImGui::SetItemTooltip("%s", kNavigations[i].help);
    }
}

void ViewControl::find_fly_keys(platform::Host& host) {
    using platform::Key;
    constexpr std::array kKeys{Key::kD, Key::kA, Key::kW, Key::kS, Key::kE, Key::kQ};
    for (size_t i = 0; i < kKeys.size(); ++i) {
        const std::string sign = host.sign_on(kKeys[i]);
        const bool letter = sign.size() == 1 && sign[0] >= 'a' && sign[0] <= 'z';
        fly_keys_[i] = letter ? static_cast<ImGuiKey>(ImGuiKey_A + (sign[0] - 'a')) : imgui_key(kKeys[i]);
    }
}

void ViewControl::handle(const platform::Event& event) {
    if (const auto* pinch = std::get_if<platform::Pinch>(&event)) pinch_ *= pinch->scale;
    if (const auto* wheel = std::get_if<platform::Wheel>(&event)) scrolled_by_ = wheel->source;
}

void ViewControl::place(ImVec2 origin, ImVec2 size, const std::optional<Box>& scene) {
    origin_ = origin;
    size_ = size;
    frame_ = camera_frame(camera, size.x / size.y, scene ? reach_of(camera, to_float(scene->lo), to_float(scene->hi)) : 0.0f);
}

ImVec2 ViewControl::to_view(ImVec2 p) const { return {(p.x - origin_.x) / size_.x * 2.0f - 1.0f, 1.0f - (p.y - origin_.y) / size_.y * 2.0f}; }
ImVec2 ViewControl::to_screen(const ScreenPoint& p) const { return {origin_.x + (p.x + 1.0f) * 0.5f * size_.x, origin_.y + (1.0f - p.y) * 0.5f * size_.y}; }
Ray ViewControl::ray_at(ImVec2 screen) const {
    const ImVec2 at = to_view(screen);
    return camera_ray(frame_, at.x, at.y);
}

std::optional<ViewControl::Motion> ViewControl::clicked() const {
    const ImGuiIO& io = ImGui::GetIO();
    const bool command = io.KeyCtrl || io.KeySuper;
    const bool left = ImGui::IsMouseClicked(ImGuiMouseButton_Left), middle = ImGui::IsMouseClicked(ImGuiMouseButton_Middle), right = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (style_ == Navigation::Maya && io.KeyAlt && (left || middle || right)) return left ? Motion::Orbit : (middle ? Motion::Pan : Motion::Zoom);
    if (middle && style_ == Navigation::Blender) return command ? Motion::Zoom : (io.KeyShift ? Motion::Pan : Motion::Orbit);
    if (middle && style_ == Navigation::Fusion) return io.KeyShift ? Motion::Orbit : Motion::Pan;
    if (middle || (left && ImGui::IsKeyDown(ImGuiKey_Space))) return Motion::Pan;
    if (right) return io.KeyShift ? Motion::Pan : Motion::Orbit;
    return std::nullopt;
}

ViewControl::Motion ViewControl::finger_motion() const {
    const ImGuiIO& io = ImGui::GetIO();
    const bool fusion = style_ == Navigation::Fusion;
    if (io.KeyCtrl || io.KeySuper || style_ == Navigation::Mouse || style_ == Navigation::Maya) return Motion::Zoom;
    return io.KeyShift != fusion ? Motion::Pan : Motion::Orbit;
}

// The view moves around what is under the pointer. Pictures keep their center, which turntables turn around.
void ViewControl::grip(const Ray& ray, const Editor& editor) {
    flying_ = false;
    pivot_ = camera.target;
    if (editor.mode == Mode::Render) return;
    if (const auto hit = editor.pick(ray)) {
        pivot_ = ray.origin + ray.direction * hit->voxel.distance;
        camera = focused_on(camera, pivot_);
    }
}

void ViewControl::orbit(float dx, float dy) {
    if (dx == 0.0f && dy == 0.0f) return;
    const CameraFrame now = camera_frame(camera, 1.0f);
    const Vec3f around = flying_ && !now.orthographic ? now.eye : pivot_;
    camera = turned_to(camera, around, camera.yaw - dx * kTurnPerPixel, camera.pitch + dy * kTurnPerPixel);
}

void ViewControl::pan(float dx, float dy) {
    const float reach = frame_.orthographic ? 1.0f : camera.distance;
    camera.target = camera.target - frame_.right * (dx * 2.0f / size_.x * reach) + frame_.up * (dy * 2.0f / size_.y * reach);
}

void ViewControl::zoom(const Ray& ray, const Editor& editor, float factor) {
    grip(ray, editor);
    const float toward = dot(ray.direction, frame_.forward);
    // Off all objects it goes by how deep the target is.
    if (editor.mode == Mode::Sculpt && toward > 0.01f) pivot_ = ray.origin + ray.direction * (dot(camera.target - ray.origin, frame_.forward) / toward);
    camera = zoomed_at(camera, pivot_, factor);
}

void ViewControl::wheel(const Ray& ray, const Editor& editor) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseWheel == 0.0f && io.MouseWheelH == 0.0f) return;
    const bool fingers = scrolled_by_ == platform::Wheel::Source::Fingers || (scrolled_by_ == platform::Wheel::Source::Unknown && style_ == Navigation::Trackpad);
    if (!fingers) return zoom(ray, editor, std::pow(0.9f, io.MouseWheel));
    // The view glides on after the fingers are gone, and by then the keys may be up.
    const double now = ImGui::GetTime();
    if (now - scrolled_at_ > kScrollPause) {
        scrolling_ = finger_motion();
        grip(ray, editor);
    }
    scrolled_at_ = now;
    const float dx = io.MouseWheelH * kPixelsPerScroll, dy = io.MouseWheel * kPixelsPerScroll;
    if (scrolling_ == Motion::Orbit) return orbit(dx, dy);
    if (scrolling_ == Motion::Pan) return pan(dx, dy);
    zoom(ray, editor, std::exp(-dy * kZoomPerPixel));
}

void ViewControl::scroll(const Ray& ray, const Editor& editor, bool hovered) {
    if (hovered) wheel(ray, editor);
    if (const float pinch = std::exchange(pinch_, 1.0f); hovered && pinch != 1.0f) zoom(ray, editor, 1.0f / pinch);
}

void ViewControl::begin(Motion motion, const Ray& ray, const Editor& editor) {
    motion_ = motion;
    grip(ray, editor);
}

void ViewControl::drag(float dx, float dy) {
    switch (motion_) {
        case Motion::Orbit:
            fly();
            return orbit(dx, dy);
        case Motion::Pan: return pan(dx, dy);
        case Motion::Zoom: camera = zoomed_at(camera, pivot_, std::exp((dy - dx) * kZoomPerPixel));
    }
}

void ViewControl::fly() {
    const auto along = [&](size_t forth, size_t back) { return static_cast<float>(ImGui::IsKeyDown(fly_keys_[forth])) - static_cast<float>(ImGui::IsKeyDown(fly_keys_[back])); };
    const Vec3f step{along(0, 1), along(2, 3), along(4, 5)};
    if (step == Vec3f{}) return;
    flying_ = true;
    const ImGuiIO& io = ImGui::GetIO();
    // The first frame after a rest counts the rest too.
    const float seconds = std::min(io.DeltaTime, 0.05f);
    camera = flown(camera, step * (std::clamp(camera.distance, 16.0f, 512.0f) * (io.KeyShift ? 3.0f : 1.0f) * seconds));
}

std::optional<Camera> ViewControl::stored(const Editor& editor, int slot) {
    for (const CameraSlot& c : editor.document().cameras)
        if (c.id == slot) return camera_from(c.attributes);
    return std::nullopt;
}

void ViewControl::store(Editor& editor, int slot) const {
    Document doc = editor.document();
    auto it = std::find_if(doc.cameras.begin(), doc.cameras.end(), [&](const CameraSlot& c) { return c.id == slot; });
    if (it == doc.cameras.end()) it = doc.cameras.insert(it, {slot, {}});
    Camera view = camera;
    if (editor.mode == Mode::Render) view.field_of_view = editor.render_settings().field_of_view;
    it->attributes = with_camera(it->attributes, view);
    editor.apply(std::move(doc));
}

void ViewControl::recall(Editor& editor, int slot) {
    const std::optional<Camera> view = stored(editor, slot);
    if (!view) return;
    camera = *view;
    if (editor.mode != Mode::Render) return;
    RenderSettings settings = editor.render_settings();
    if (std::abs(settings.field_of_view - view->field_of_view) < 0.01f) return;
    settings.field_of_view = view->field_of_view;
    editor.apply(editor.document_with(settings));
}

ImVec2 ViewControl::cube_middle() const { return {origin_.x + size_.x - 50.0f, origin_.y + 50.0f}; }

bool ViewControl::use_cube(const Editor& editor, bool hovered) {
    cube_face_.reset();
    if (!show_cube || editor.mode != Mode::Sculpt || !hovered) return false;
    for (size_t i = 0; i < kFaces.size(); ++i)
        if (contains(shown_face(kFaces[i], frame_, cube_middle()), ImGui::GetIO().MousePos)) cube_face_ = i;
    if (!cube_face_) return false;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const CubeFace& face = kFaces[*cube_face_];
        // Isometric only knows its own four angles.
        if (camera.projection == Projection::Isometric) camera.projection = Projection::Orthographic;
        const auto bounds = editor.selected_bounds();
        camera = turned_to(camera, bounds ? to_float(bounds->lo + bounds->hi) * 0.5f : camera.target, face.yaw, face.pitch);
    }
    return true;
}

void ViewControl::draw_cube() const {
    if (!show_cube) return;
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    for (size_t i = 0; i < kFaces.size(); ++i) {
        const ShownFace f = shown_face(kFaces[i], frame_, cube_middle());
        if (f.facing <= 0.0f) continue;
        const bool lit = cube_face_ == i;
        const int shade = static_cast<int>(58.0f + 40.0f * f.facing);
        draw.AddConvexPolyFilled(f.corners.data(), 4, lit ? IM_COL32(217, 140, 46, 235) : IM_COL32(shade, shade + 4, shade + 14, 225));
        draw.AddPolyline(f.corners.data(), 4, IM_COL32(24, 26, 31, 255), ImDrawFlags_Closed, 1.5f);
        if (f.facing < 0.45f) continue;
        constexpr float kLetters = 10.0f;
        const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(kLetters, FLT_MAX, 0.0f, kFaces[i].name);
        draw.AddText(ImGui::GetFont(), kLetters, {f.middle.x - size.x * 0.5f, f.middle.y - size.y * 0.5f}, IM_COL32(235, 238, 244, 255), kFaces[i].name);
    }
}

}  // namespace vxl
