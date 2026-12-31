#include "navigation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include <imgui_internal.h>

#include "app.hpp"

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

void App::load_navigation() {
    const std::string text = host_.load_setting("navigation");
    if (text.empty()) return;
    const auto style = std::find_if(kNavigations.begin(), kNavigations.end(), [&](const NavigationInfo& n) { return text == n.name; });
    if (style == kNavigations.end()) throw InvalidArgument("unknown navigation in the settings: " + text);
    navigation_ = static_cast<Navigation>(style - kNavigations.begin());
}

void App::navigation_menu() {
    for (size_t i = 0; i < kNavigations.size(); ++i) {
        const Navigation style = static_cast<Navigation>(i);
        if (ImGui::MenuItem((std::string(kNavigations[i].name) + "##navigation").c_str(), nullptr, navigation_ == style)) {
            navigation_ = style;
            host_.save_setting("navigation", kNavigations[i].name);
        }
        ImGui::SetItemTooltip("%s", kNavigations[i].help);
    }
}

// Flying goes by where the keys are, everything else by what is printed on them.
void App::read_keyboard() {
    using platform::Key;
    std::map<ImGuiKey, std::string> signs;
    for (const Key k : {Key::kApostrophe, Key::kComma, Key::kMinus, Key::kPeriod, Key::kSlash, Key::kSemicolon, Key::kEqual, Key::kLeftBracket, Key::kBackslash, Key::kRightBracket, Key::kGraveAccent})
        if (const std::string sign = host_.sign_on(k); !sign.empty()) signs[imgui_key(k)] = sign;
    keys_.set_signs(std::move(signs));
    constexpr std::array kKeys{Key::kD, Key::kA, Key::kW, Key::kS, Key::kE, Key::kQ};
    for (size_t i = 0; i < kKeys.size(); ++i) {
        const std::string sign = host_.sign_on(kKeys[i]);
        const bool letter = sign.size() == 1 && sign[0] >= 'a' && sign[0] <= 'z';
        fly_keys_[i] = letter ? static_cast<ImGuiKey>(ImGuiKey_A + (sign[0] - 'a')) : imgui_key(kKeys[i]);
    }
}

App::Drag App::camera_drag() const {
    const ImGuiIO& io = ImGui::GetIO();
    const bool command = io.KeyCtrl || io.KeySuper;
    const bool left = ImGui::IsMouseClicked(ImGuiMouseButton_Left), middle = ImGui::IsMouseClicked(ImGuiMouseButton_Middle), right = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (navigation_ == Navigation::Maya && io.KeyAlt && (left || middle || right)) return left ? Drag::Orbit : (middle ? Drag::Pan : Drag::Zoom);
    if (middle && navigation_ == Navigation::Blender) return command ? Drag::Zoom : (io.KeyShift ? Drag::Pan : Drag::Orbit);
    if (middle && navigation_ == Navigation::Fusion) return io.KeyShift ? Drag::Orbit : Drag::Pan;
    if (middle || (left && ImGui::IsKeyDown(ImGuiKey_Space))) return Drag::Pan;
    if (right) return io.KeyShift ? Drag::Pan : Drag::Orbit;
    return Drag::None;
}

App::Drag App::finger_drag() const {
    const ImGuiIO& io = ImGui::GetIO();
    const bool fusion = navigation_ == Navigation::Fusion;
    if (io.KeyCtrl || io.KeySuper || navigation_ == Navigation::Mouse || navigation_ == Navigation::Maya) return Drag::Zoom;
    return io.KeyShift != fusion ? Drag::Pan : Drag::Orbit;
}

// The view moves around what is under the pointer. Pictures keep their center, which turntables turn around.
void App::grip(const Ray& ray) {
    flying_ = false;
    pivot_ = camera_.target;
    if (editor_.mode == Mode::Render) return;
    if (const auto hit = editor_.pick(ray)) {
        pivot_ = ray.origin + ray.direction * hit->voxel.distance;
        camera_ = focused_on(camera_, pivot_);
    }
}

void App::orbit(float dx, float dy) {
    if (dx == 0.0f && dy == 0.0f) return;
    const CameraFrame now = camera_frame(camera_, 1.0f);
    const Vec3f around = flying_ && !now.orthographic ? now.eye : pivot_;
    camera_ = turned_to(camera_, around, camera_.yaw - dx * kTurnPerPixel, camera_.pitch + dy * kTurnPerPixel);
}

void App::pan(float dx, float dy) {
    const float reach = view_.orthographic ? 1.0f : camera_.distance;
    camera_.target = camera_.target - view_.right * (dx * 2.0f / view_size_.x * reach) + view_.up * (dy * 2.0f / view_size_.y * reach);
}

void App::zoom(const Ray& ray, float factor) {
    grip(ray);
    const float toward = dot(ray.direction, view_.forward);
    // Off all objects it goes by how deep the target is.
    if (editor_.mode == Mode::Sculpt && toward > 0.01f) pivot_ = ray.origin + ray.direction * (dot(camera_.target - ray.origin, view_.forward) / toward);
    camera_ = zoomed_at(camera_, pivot_, factor);
}

void App::scroll(const Ray& ray) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseWheel == 0.0f && io.MouseWheelH == 0.0f) return;
    const bool fingers = scrolled_by_ == platform::Wheel::Source::Fingers || (scrolled_by_ == platform::Wheel::Source::Unknown && navigation_ == Navigation::Trackpad);
    if (!fingers) return zoom(ray, std::pow(0.9f, io.MouseWheel));
    // The view glides on after the fingers are gone, and by then the keys may be up.
    const double now = ImGui::GetTime();
    if (now - scrolled_at_ > kScrollPause) {
        scrolling_ = finger_drag();
        grip(ray);
    }
    scrolled_at_ = now;
    const float dx = io.MouseWheelH * kPixelsPerScroll, dy = io.MouseWheel * kPixelsPerScroll;
    if (scrolling_ == Drag::Orbit) return orbit(dx, dy);
    if (scrolling_ == Drag::Pan) return pan(dx, dy);
    zoom(ray, std::exp(-dy * kZoomPerPixel));
}

void App::drag_zoom(float dx, float dy) { camera_ = zoomed_at(camera_, pivot_, std::exp((dy - dx) * kZoomPerPixel)); }

void App::fly() {
    const auto along = [&](size_t forth, size_t back) { return static_cast<float>(ImGui::IsKeyDown(fly_keys_[forth])) - static_cast<float>(ImGui::IsKeyDown(fly_keys_[back])); };
    const Vec3f step{along(0, 1), along(2, 3), along(4, 5)};
    if (step == Vec3f{}) return;
    flying_ = true;
    const ImGuiIO& io = ImGui::GetIO();
    // The first frame after a rest counts the rest too.
    const float seconds = std::min(io.DeltaTime, 0.05f);
    camera_ = flown(camera_, step * (std::clamp(camera_.distance, 16.0f, 512.0f) * (io.KeyShift ? 3.0f : 1.0f) * seconds));
}

ImVec2 App::cube_middle() const { return {view_origin_.x + view_size_.x - 50.0f, view_origin_.y + 50.0f}; }

bool App::use_cube(bool hovered) {
    cube_face_.reset();
    if (!show_cube_ || editor_.mode != Mode::Sculpt || !hovered || drag_ != Drag::None) return false;
    for (size_t i = 0; i < kFaces.size(); ++i)
        if (contains(shown_face(kFaces[i], view_, cube_middle()), ImGui::GetIO().MousePos)) cube_face_ = i;
    if (!cube_face_) return false;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const CubeFace& face = kFaces[*cube_face_];
        // Isometric only knows its own four angles.
        if (camera_.projection == Projection::Isometric) camera_.projection = Projection::Orthographic;
        const auto bounds = editor_.selected_bounds();
        camera_ = turned_to(camera_, bounds ? to_float(bounds->lo + bounds->hi) * 0.5f : camera_.target, face.yaw, face.pitch);
    }
    return true;
}

void App::draw_cube() {
    if (!show_cube_) return;
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    for (size_t i = 0; i < kFaces.size(); ++i) {
        const ShownFace f = shown_face(kFaces[i], view_, cube_middle());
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
