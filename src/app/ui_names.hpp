#pragma once

#include <optional>
#include <string>

#include <imgui.h>

namespace vxl {

// Finds widgets by their label, for scripted runs of the app.
void track_widgets(bool enabled);
struct WidgetBox {
    ImVec2 low{}, high{};
};
void forget_widgets();
// Looks among the widgets drawn since. The first of several with one label wins.
std::optional<WidgetBox> find_widget(const std::string& label);
// The tab a docked panel is dragged by.
std::optional<WidgetBox> find_panel_tab(const std::string& panel);

}  // namespace vxl
