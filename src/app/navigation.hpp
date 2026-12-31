#pragma once

#include <array>
#include <optional>

#include <imgui.h>

#include "editor.hpp"
#include "platform/platform.hpp"
#include "render/camera.hpp"

namespace vxl {

// How the mouse or trackpad moves the view. In all of them the right button orbits, and pans with Shift. A wheel and pinching zoom.
enum class Navigation { Mouse, Trackpad, Blender, Fusion, Maya };
struct NavigationInfo {
    const char* name;  // also in the settings, so it must stay
    const char* help;
};
inline constexpr std::array<NavigationInfo, 5> kNavigations{{
    {"Mouse", "Right button orbits, middle button pans. Two fingers zoom"},
    {"Trackpad", "Two fingers orbit, with Shift they pan, with Cmd or Ctrl they zoom. Pinching zooms too"},
    {"Blender", "Middle button orbits, with Shift it pans, with Cmd or Ctrl it zooms. Two fingers do the same"},
    {"Fusion 360", "Middle button pans, with Shift it orbits. Two fingers do the same, and pinching zooms"},
    {"Autodesk Maya", "With Alt, left button orbits, middle pans, right zooms. Two fingers zoom. Pick colors with the Pick tool instead of Alt"},
}};
#ifdef __APPLE__
inline constexpr Navigation kUsualNavigation = Navigation::Trackpad;
#else
inline constexpr Navigation kUsualNavigation = Navigation::Mouse;
#endif

// The camera of the view, and how the mouse, the trackpad and the keys move it.
class ViewControl {
public:
    enum class Motion { Orbit, Pan, Zoom };

    void load_style(platform::Host& host);
    void style_menu(platform::Host& host);
    // Flying goes by where the keys are, not by what is printed on them.
    void find_fly_keys(platform::Host& host);
    void handle(const platform::Event& event);

    // Where the view is on screen, and what is in it.
    void place(ImVec2 origin, ImVec2 size, const std::optional<Box>& scene);
    const CameraFrame& frame() const { return frame_; }
    ImVec2 origin() const { return origin_; }
    ImVec2 size() const { return size_; }
    ImVec2 to_view(ImVec2 screen) const;
    ImVec2 to_screen(const ScreenPoint& p) const;
    Ray ray_at(ImVec2 screen) const;

    // What a click in this frame starts.
    std::optional<Motion> clicked() const;
    void begin(Motion motion, const Ray& ray, const Editor& editor);
    void drag(float dx, float dy);
    // Whether the keys moved the view in this drag, so that they may go on.
    bool flying() const { return flying_ && motion_ == Motion::Orbit; }
    // Wheel and pinching.
    void scroll(const Ray& ray, const Editor& editor, bool hovered);

    // The views that are kept in the scene, 0 to 9.
    static std::optional<Camera> stored(const Editor& editor, int slot);
    void store(Editor& editor, int slot) const;
    void recall(Editor& editor, int slot);

    // True while the pointer is on it.
    bool use_cube(const Editor& editor, bool hovered);
    void draw_cube() const;

    Camera camera;
    bool show_cube = false;

private:
    // What two fingers do that start moving now.
    Motion finger_motion() const;
    void grip(const Ray& ray, const Editor& editor);
    void orbit(float dx, float dy);
    void pan(float dx, float dy);
    void zoom(const Ray& ray, const Editor& editor, float factor);
    void wheel(const Ray& ray, const Editor& editor);
    void fly();
    ImVec2 cube_middle() const;

    Navigation style_ = kUsualNavigation;
    CameraFrame frame_;
    ImVec2 origin_{}, size_{};
    Motion motion_ = Motion::Orbit;
    Vec3f pivot_{};  // what the view turns around
    Motion scrolling_ = Motion::Orbit;
    double scrolled_at_ = -1.0;
    platform::Wheel::Source scrolled_by_{};
    float pinch_ = 1.0f;
    bool flying_ = false;
    std::array<ImGuiKey, 6> fly_keys_{};  // right, left, ahead, back, up, down
    std::optional<size_t> cube_face_;     // under the pointer
};

}  // namespace vxl
