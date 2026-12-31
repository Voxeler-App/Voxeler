#pragma once

#include <godot_cpp/classes/editor_import_plugin.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>

namespace vxl::godot_plugin {

// Turns .vxlr files in a project into scenes, and does so again when they change.
class VoxelerSceneImporter : public godot::EditorImportPlugin {
    GDCLASS(VoxelerSceneImporter, godot::EditorImportPlugin)

public:
    godot::String _get_importer_name() const override { return "voxeler.scene"; }
    godot::String _get_visible_name() const override { return "Voxeler Scene"; }
    godot::PackedStringArray _get_recognized_extensions() const override { return {"vxlr"}; }
    godot::String _get_save_extension() const override { return "scn"; }
    godot::String _get_resource_type() const override { return "PackedScene"; }
    float _get_priority() const override { return 1.0f; }
    int32_t _get_import_order() const override { return 0; }
    int32_t _get_preset_count() const override { return 1; }
    godot::String _get_preset_name(int32_t) const override { return "Default"; }
    godot::TypedArray<godot::Dictionary> _get_import_options(const godot::String& path, int32_t preset) const override;
    bool _get_option_visibility(const godot::String& path, const godot::StringName& option, const godot::Dictionary& options) const override;
    godot::Error _import(const godot::String& source, const godot::String& save_path, const godot::Dictionary& options, const godot::TypedArray<godot::String>& platform_variants,
                         const godot::TypedArray<godot::String>& gen_files) const override;

protected:
    static void _bind_methods() {}
};

class VoxelerPlugin : public godot::EditorPlugin {
    GDCLASS(VoxelerPlugin, godot::EditorPlugin)

public:
    void _enter_tree() override;
    void _exit_tree() override;

protected:
    static void _bind_methods() {}

private:
    godot::Ref<VoxelerSceneImporter> importer_;
};

}  // namespace vxl::godot_plugin
