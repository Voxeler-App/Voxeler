#pragma once

#include <array>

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

}  // namespace vxl
