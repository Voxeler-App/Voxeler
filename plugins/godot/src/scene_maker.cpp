#include "scene_maker.hpp"

#include <map>
#include <set>
#include <vector>

#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

namespace vxl::godot_plugin {
namespace {

using namespace godot;

Ref<ImageTexture> texture_of(const VxlImage& image) {
    if (!image.pixels) return {};
    PackedByteArray bytes;
    bytes.resize(int64_t{4} * image.width * image.height);
    std::copy_n(image.pixels, bytes.size(), bytes.ptrw());
    const Ref<Image> out = Image::create_from_data(image.width, image.height, false, Image::FORMAT_RGBA8, bytes);
    out->generate_mipmaps();
    return ImageTexture::create_from_image(out);
}

struct Materials {
    Ref<StandardMaterial3D> solid, glass;
};

Materials materials_of(const VxlScene* scene) {
    Ref<StandardMaterial3D> solid;
    solid.instantiate();
    solid->set_name("voxels");
    // Crisp up close, smooth from afar.
    solid->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_NEAREST_WITH_MIPMAPS);
    solid->set_flag(BaseMaterial3D::FLAG_USE_TEXTURE_REPEAT, false);
    solid->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, texture_of(vxl_image(scene, VXL_COLOR)));
    const Ref<ImageTexture> surface = texture_of(vxl_image(scene, VXL_SURFACE));
    solid->set_texture(BaseMaterial3D::TEXTURE_ROUGHNESS, surface);
    solid->set_roughness_texture_channel(BaseMaterial3D::TEXTURE_CHANNEL_GREEN);
    solid->set_roughness(1.0f);
    solid->set_texture(BaseMaterial3D::TEXTURE_METALLIC, surface);
    solid->set_metallic_texture_channel(BaseMaterial3D::TEXTURE_CHANNEL_BLUE);
    solid->set_metallic(1.0f);
    if (const Ref<ImageTexture> glow = texture_of(vxl_image(scene, VXL_GLOW)); glow.is_valid()) {
        solid->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
        solid->set_texture(BaseMaterial3D::TEXTURE_EMISSION, glow);
        solid->set_emission_energy_multiplier(vxl_glow_strength(scene));
    }
    const Ref<StandardMaterial3D> glass = solid->duplicate();
    glass->set_name("glass");
    glass->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    return {solid, glass};
}

// All levels of detail share the corners, one after the other. Godot chooses the level by how far it strays from the exact shape.
void add_surface(const Ref<ArrayMesh>& mesh, const VxlScene* scene, int32_t object, int32_t glass, const Ref<Material>& material) {
    PackedVector3Array points, normals;
    PackedVector2Array places;
    PackedInt32Array indices;
    Dictionary levels;
    int64_t last_size = 0;
    float last_error = 0.0f;
    for (int32_t level = 0;; ++level) {
        const VxlMesh m = vxl_mesh(scene, object, level, glass);
        if (!m.points) break;
        const float error = vxl_error(scene, object, level);
        if (level > 0 && (m.index_count >= last_size || error <= last_error)) continue;
        const int64_t first = points.size();
        for (uint32_t i = 0; i < m.corners; ++i) {
            points.push_back({m.points[3 * i], m.points[3 * i + 1], m.points[3 * i + 2]});
            normals.push_back({m.normals[3 * i], m.normals[3 * i + 1], m.normals[3 * i + 2]});
            places.push_back({m.places[2 * i], m.places[2 * i + 1]});
        }
        PackedInt32Array own;
        own.resize(m.index_count);
        // Front sides are clockwise in Godot.
        for (uint32_t i = 0; i < m.index_count; i += 3)
            for (uint32_t k = 0; k < 3; ++k) own.set(i + k, static_cast<int32_t>(first + m.indices[i + 2 - k]));
        if (level == 0) indices = own;
        else levels[error] = own;
        last_size = m.index_count;
        last_error = error;
    }
    if (points.is_empty()) return;
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = points;
    arrays[Mesh::ARRAY_NORMAL] = normals;
    arrays[Mesh::ARRAY_TEX_UV] = places;
    arrays[Mesh::ARRAY_INDEX] = indices;
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, {}, levels);
    mesh->surface_set_material(mesh->get_surface_count() - 1, material);
}

// What a node shows from one time on.
struct Look {
    int32_t object = 0;
    Vector3 at;
    bool shown = false;
};
using Looks = std::map<float, Look>;

// Of all places of one node, only one of which is shown at a time.
Looks looks_of(const std::vector<VxlPlace>& places) {
    std::set<float> times;
    for (const VxlPlace& p : places)
        for (int32_t i = 0; i < p.stand_count; ++i) times.insert(p.stands[i].seconds);
    Looks out;
    Look now{places.front().object, {}, false};
    for (const float time : times) {
        now.shown = false;
        for (const VxlPlace& p : places) {
            int32_t i = 0;
            while (i + 1 < p.stand_count && p.stands[i + 1].seconds <= time) ++i;
            const VxlStand& s = p.stands[i];
            if (s.shown) now = {p.object, {s.at[0], s.at[1], s.at[2]}, true};
        }
        out[time] = now;
    }
    return out;
}

template <typename Value>
void add_track(const Ref<Animation>& animation, const MeshInstance3D& node, const char* property, const Looks& looks, const Value& value) {
    int32_t track = -1;
    Variant last = value(looks.begin()->second);
    for (const auto& [time, look] : looks) {
        const Variant now = value(look);
        if (now == last) continue;
        if (track < 0) {
            track = animation->add_track(Animation::TYPE_VALUE);
            animation->track_set_path(track, String(node.get_name()) + String(":") + String(property));
            animation->value_track_set_update_mode(track, Animation::UPDATE_DISCRETE);
            animation->track_insert_key(track, 0.0, last);
        }
        animation->track_insert_key(track, time, now);
        last = now;
    }
}

}  // namespace

Node3D* made_nodes(const VxlScene* scene, const String& name, bool loops) {
    const Materials materials = materials_of(scene);
    std::vector<Ref<ArrayMesh>> meshes;
    for (int32_t i = 0; i < vxl_object_count(scene); ++i) {
        Ref<ArrayMesh>& mesh = meshes.emplace_back();
        mesh.instantiate();
        add_surface(mesh, scene, i, 0, materials.solid);
        add_surface(mesh, scene, i, 1, materials.glass);
    }
    std::map<int32_t, std::vector<VxlPlace>> nodes;
    for (int32_t i = 0; i < vxl_place_count(scene); ++i) {
        const VxlPlace p = vxl_place(scene, i);
        nodes[p.node].push_back(p);
    }

    Node3D* root = memnew(Node3D);
    root->set_name(name.validate_node_name());
    Ref<Animation> animation;
    animation.instantiate();
    animation->set_length(vxl_duration(scene));
    animation->set_loop_mode(loops ? Animation::LOOP_LINEAR : Animation::LOOP_NONE);
    for (const auto& [id, places] : nodes) {
        const Looks looks = looks_of(places);
        const Look& first = looks.begin()->second;
        const auto mesh_of = [&](const Look& look) { return meshes[static_cast<size_t>(look.object)]; };
        MeshInstance3D* node = memnew(MeshInstance3D);
        const String label = String::utf8(places.front().name).validate_node_name();
        node->set_name(label.is_empty() ? String("Object") : label);
        node->set_mesh(mesh_of(first));
        node->set_position(first.at);
        node->set_visible(first.shown);
        root->add_child(node, true);
        node->set_owner(root);
        add_track(animation, *node, "mesh", looks, [&](const Look& l) { return Variant(mesh_of(l)); });
        add_track(animation, *node, "position", looks, [](const Look& l) { return Variant(l.at); });
        add_track(animation, *node, "visible", looks, [](const Look& l) { return Variant(l.shown); });
    }
    if (animation->get_track_count() == 0) return root;
    Ref<AnimationLibrary> library;
    library.instantiate();
    library->add_animation("animation", animation);
    AnimationPlayer* player = memnew(AnimationPlayer);
    player->set_name("AnimationPlayer");
    player->add_animation_library("", library);
    root->add_child(player, true);
    player->set_owner(root);
    return root;
}

}  // namespace vxl::godot_plugin
