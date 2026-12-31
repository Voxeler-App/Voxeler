#include <godot_cpp/classes/editor_plugin_registration.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "scene_importer.hpp"

namespace {

void start(godot::ModuleInitializationLevel level) {
    if (level != godot::MODULE_INITIALIZATION_LEVEL_EDITOR) return;
    GDREGISTER_INTERNAL_CLASS(vxl::godot_plugin::VoxelerSceneImporter);
    GDREGISTER_INTERNAL_CLASS(vxl::godot_plugin::VoxelerPlugin);
    godot::EditorPlugins::add_by_type<vxl::godot_plugin::VoxelerPlugin>();
}
void stop(godot::ModuleInitializationLevel level) {
    if (level == godot::MODULE_INITIALIZATION_LEVEL_EDITOR) godot::EditorPlugins::remove_by_type<vxl::godot_plugin::VoxelerPlugin>();
}

}  // namespace

extern "C" GDExtensionBool GDE_EXPORT voxeler_init(GDExtensionInterfaceGetProcAddress get_address, GDExtensionClassLibraryPtr library, GDExtensionInitialization* out) {
    const godot::GDExtensionBinding::InitObject init(get_address, library, out);
    init.register_initializer(start);
    init.register_terminator(stop);
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_EDITOR);
    return init.init();
}
