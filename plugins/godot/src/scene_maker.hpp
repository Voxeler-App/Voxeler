#pragma once

#include <godot_cpp/classes/node3d.hpp>

#include "plugin/voxeler.h"

namespace vxl::godot_plugin {

// A node for each object, and an AnimationPlayer when something changes. The caller owns it.
godot::Node3D* made_nodes(const VxlScene* scene, const godot::String& name, bool loops);

}  // namespace vxl::godot_plugin
