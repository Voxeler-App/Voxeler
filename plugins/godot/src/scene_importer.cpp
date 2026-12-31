#include "scene_importer.hpp"

#include <memory>

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/core/error_macros.hpp>

#include "scene_maker.hpp"

namespace vxl::godot_plugin {
namespace {

using namespace godot;

constexpr const char *kVoxelSize = "mesh/voxel_size", *kSeparate = "mesh/separate_objects", *kPivot = "mesh/pivot", *kDetail = "mesh/detail", *kLevels = "mesh/levels_of_detail",
                     *kTexels = "mesh/pixels_per_voxel", *kAnimated = "animation/import", *kLoops = "animation/loop", *kRate = "animation/frames_per_second";

Dictionary option(const char* name, const Variant& usual, PropertyHint hint = PROPERTY_HINT_NONE, const char* hint_text = "") {
    Dictionary out;
    out["name"] = name;
    out["default_value"] = usual;
    out["property_hint"] = hint;
    out["hint_string"] = hint_text;
    return out;
}

VxlOptions options_from(const Dictionary& chosen) {
    return {chosen[kVoxelSize], chosen[kDetail], chosen[kLevels], chosen[kTexels], chosen[kPivot], bool(chosen[kSeparate]) ? 1 : 0, bool(chosen[kAnimated]) ? 1 : 0, chosen[kRate]};
}

struct Close {
    void operator()(VxlScene* scene) const { vxl_close(scene); }
};

}  // namespace

TypedArray<Dictionary> VoxelerSceneImporter::_get_import_options(const String&, int32_t) const {
    const VxlOptions usual = vxl_usual_options();
    TypedArray<Dictionary> out;
    out.append(option(kVoxelSize, usual.voxel_size, PROPERTY_HINT_RANGE, "0.001,10,0.001,or_greater,suffix:m"));
    out.append(option(kSeparate, usual.separate != 0));
    out.append(option(kPivot, usual.pivot, PROPERTY_HINT_ENUM, "Feet,Center,Scene Origin"));
    out.append(option(kDetail, usual.detail, PROPERTY_HINT_RANGE, "0.01,1,0.01"));
    out.append(option(kLevels, 3, PROPERTY_HINT_RANGE, "1,8,1"));
    out.append(option(kTexels, usual.texels, PROPERTY_HINT_RANGE, "1,8,1"));
    out.append(option(kAnimated, usual.animated != 0));
    out.append(option(kLoops, true));
    out.append(option(kRate, usual.rate, PROPERTY_HINT_RANGE, "0,60,1"));
    return out;
}

bool VoxelerSceneImporter::_get_option_visibility(const String&, const StringName& name, const Dictionary& options) const {
    return (name != StringName(kLoops) && name != StringName(kRate)) || bool(options[kAnimated]);
}

Error VoxelerSceneImporter::_import(const String& source, const String& save_path, const Dictionary& options, const TypedArray<String>&, const TypedArray<String>&) const {
    const PackedByteArray bytes = FileAccess::get_file_as_bytes(source);
    ERR_FAIL_COND_V_MSG(bytes.is_empty(), ERR_FILE_CANT_READ, "Voxeler cannot read " + source);
    const VxlOptions chosen = options_from(options);
    const std::unique_ptr<VxlScene, Close> scene(vxl_open(bytes.ptr(), static_cast<size_t>(bytes.size()), &chosen));
    ERR_FAIL_COND_V_MSG(!scene, ERR_FILE_CORRUPT, "Voxeler cannot import " + source + ": " + String::utf8(vxl_problem()));
    Node3D* root = made_nodes(scene.get(), source.get_file().get_basename(), options[kLoops]);
    Ref<PackedScene> packed;
    packed.instantiate();
    const Error problem = packed->pack(root);
    memdelete(root);
    if (problem != OK) return problem;
    return ResourceSaver::get_singleton()->save(packed, save_path + String(".") + _get_save_extension(), ResourceSaver::FLAG_COMPRESS);
}

void VoxelerPlugin::_enter_tree() {
    importer_.instantiate();
    add_import_plugin(importer_);
}

void VoxelerPlugin::_exit_tree() {
    remove_import_plugin(importer_);
    importer_.unref();
}

}  // namespace vxl::godot_plugin
