#include "game_export.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

#include "format/parallel.hpp"
#include "gltf.hpp"
#include "material.hpp"

namespace vxl {
namespace {

// One body of an object before it gets its texture.
struct Part {
    size_t object = 0;
    bool clear = false;
    std::vector<TriangleMesh> levels;
};

double area_of(const TriangleMesh& mesh) {
    double sum = 0.0;
    for (const auto& [a, b, c] : mesh.triangles) sum += static_cast<double>(length(cross(mesh.points[b] - mesh.points[a], mesh.points[c] - mesh.points[a]))) / 2.0;
    return sum;
}

std::vector<TriangleMesh> levels_of(const TriangleMesh& surface, const GameOptions& options, const StopFlag& stop) {
    Reducer reducer(surface, stop);
    reducer.flatten();
    const auto exact = static_cast<double>(reducer.triangles());
    std::vector<TriangleMesh> out;
    for (int level = 0; level < options.levels; ++level) {
        if (options.detail < 1.0f || level > 0) reducer.reduce_to(static_cast<size_t>(exact * std::clamp(options.detail, 0.0f, 1.0f) / (1 << level)));
        out.push_back(reducer.mesh());
    }
    return out;
}

std::pair<Vec3f, Vec3f> bounds_of(const GameObject& object) {
    Vec3f low{1e30f, 1e30f, 1e30f}, high = -low;
    for (const TexturedMesh* mesh : {&object.levels.front().solid, &object.levels.front().clear})
        for (const Vec3f p : mesh->points) {
            low = min(low, p);
            high = max(high, p);
        }
    return {low, high};
}

void move_pivot(GameObject& object, Vec3f to) {
    for (GameLevel& level : object.levels)
        for (TexturedMesh* mesh : {&level.solid, &level.clear})
            for (Vec3f& p : mesh->points) p = p - to;
    object.scene_pivot = object.scene_pivot - to;
}

std::string name_of_level(const std::string& name, size_t level) { return name + "_LOD" + std::to_string(level); }

}  // namespace

GameModel game_model(const Document& doc, int frame, const GameOptions& options, const StopFlag& stop) {
    if (options.levels < 1 || options.levels > 8) throw InvalidArgument("levels of detail must be 1 to 8");
    GameModel out;
    out.separate = options.separate;
    std::vector<BrickMap> maps;
    std::vector<Instance> shown = flatten(doc, frame);
    std::erase_if(shown, [](const Instance& i) { return !i.visible; });
    if (options.separate) {
        const std::map<int, std::string> names = node_labels(doc);
        std::vector<std::pair<int, Rotation>> kinds;
        for (Instance i : shown) {
            const std::pair kind{i.model, i.transform.rotation};
            const auto known = std::find(kinds.begin(), kinds.end(), kind);
            const auto object = static_cast<size_t>(known - kinds.begin());
            const Vec3i at = i.transform.translation;
            if (known == kinds.end()) {
                kinds.push_back(kind);
                out.objects.emplace_back();
                i.transform.translation = {};
                maps.push_back(brickmap_of_instances(doc, std::span(&i, 1)));
            }
            out.objects[object].places.push_back({names.at(i.node), to_float(at)});
        }
    } else if (!shown.empty()) {
        out.objects.push_back({{{"model", {}}}, {}, {}});
        maps.push_back(brickmap_of_instances(doc, shown));
    }

    // A float holds every whole number up to here.
    for (const BrickMap& map : maps)
        if (std::max({map.bricks.x, map.bricks.y, map.bricks.z}) > (1 << 24) / kBrickSize) throw InvalidArgument("the objects are too far apart for one mesh. Keep them separate instead.");

    std::array<bool, 256> solid{}, clear{};
    for (size_t c = 1; c < 256; ++c) {
        clear[c] = material_from((*doc.materials)[c]).kind == MaterialKind::Glass;
        solid[c] = !clear[c];
    }
    std::vector<Part> parts(maps.size() * 2);
    std::vector<double> areas(parts.size());
    parallel_for(static_cast<int>(parts.size()), [&](int i) {
        const auto n = static_cast<size_t>(i);
        Part& part = parts[n];
        part.object = n / 2;
        part.clear = n % 2 == 1;
        const TriangleMesh surface = surface_of(maps[part.object], part.clear ? clear : solid);
        areas[n] = area_of(surface);
        part.levels = levels_of(surface, options, stop);
    });
    go_on_unless(stop);

    std::vector<TextureSource> sources;
    for (Part& part : parts) {
        GameObject& object = out.objects[part.object];
        object.levels.resize(static_cast<size_t>(options.levels));
        out.plain_triangles += static_cast<size_t>(std::llround(areas[static_cast<size_t>(&part - parts.data())] * 2.0)) * object.places.size();
        for (TriangleMesh& mesh : part.levels) sources.push_back({std::move(mesh), &maps[part.object], part.clear ? clear : solid});
    }
    if (std::all_of(sources.begin(), sources.end(), [](const TextureSource& s) { return s.mesh.triangles.empty(); })) throw InvalidArgument("there is nothing visible to export");
    Unwrapped flat = unwrap(sources, options.texels, stop);
    out.width = flat.width;
    out.height = flat.height;
    out.colors = std::move(flat.colors);
    for (size_t i = 0; i < flat.meshes.size(); ++i) {
        const auto levels = static_cast<size_t>(options.levels);
        const Part& part = parts[i / levels];
        GameLevel& level = out.objects[part.object].levels[i % levels];
        (part.clear ? level.clear : level.solid) = std::move(flat.meshes[i]);
    }
    for (size_t i = 0; i < out.objects.size(); ++i) {
        GameObject& object = out.objects[i];
        const auto [low, high] = bounds_of(object);
        const Vec3f origin = to_float(maps[i].origin), feet{(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f, low.z};
        object.scene_pivot = -origin;
        move_pivot(object, feet);
        if (!options.separate) continue;
        for (GameObject::Place& place : object.places) place.at = place.at + origin + feet;
    }
    std::erase_if(out.objects, [](const GameObject& o) { return o.levels.front().triangles() == 0; });
    return out;
}

GameModel with_pivot(GameModel model, Pivot pivot) {
    if (pivot == Pivot::Feet) return model;
    for (GameObject& object : model.objects) {
        const Vec3f to = pivot == Pivot::Scene ? object.scene_pivot : Vec3f{0.0f, 0.0f, bounds_of(object).second.z * 0.5f};
        move_pivot(object, to);
        if (!model.separate) continue;
        for (GameObject::Place& place : object.places) place.at = place.at + to;
    }
    return model;
}

size_t triangles_of(const GameModel& model, size_t level) {
    size_t sum = 0;
    for (const GameObject& o : model.objects) sum += o.levels.at(level).triangles() * o.places.size();
    return sum;
}

GameTextures textures_of(const GameModel& model, const Palette& palette, const Materials& materials) {
    std::array<Rgba, 256> color{}, surface{}, glow{};
    std::array<float, 256> light{};
    float brightest = 0.0f;
    std::array<bool, 256> used{};
    for (const uint8_t c : model.colors) used[c] = true;
    const auto byte = [](float v) { return channel_of(static_cast<double>(v * 255.0f)); };
    for (size_t c = 1; c < 256; ++c) {
        const Material m = material_from(materials[c]);
        const bool metal = m.kind == MaterialKind::Metal, glass = m.kind == MaterialKind::Glass;
        color[c] = palette[c];
        // Engines have no light bending in their simplest glass, so some color stays even on clear glass.
        color[c].a = glass ? byte(1.0f - 0.75f * m.transparency) : uint8_t{255};
        surface[c] = {255, m.kind == MaterialKind::Diffuse || m.kind == MaterialKind::Emissive ? uint8_t{255} : byte(m.roughness), metal ? byte(m.metalness) : uint8_t{0}, 255};
        if (used[c] && m.kind == MaterialKind::Emissive) light[c] = radiance_of(m);
        brightest = std::max(brightest, light[c]);
    }
    for (size_t c = 1; c < 256; ++c) {
        const float share = brightest > 0.0f ? std::pow(light[c] / brightest, 1.0f / 2.2f) : 0.0f;
        const auto dimmed = [&](uint8_t v) { return byte(static_cast<float>(v) / 255.0f * share); };
        glow[c] = {dimmed(palette[c].r), dimmed(palette[c].g), dimmed(palette[c].b), 255};
    }
    const auto painted = [&](const std::array<Rgba, 256>& by_color) {
        Image image{model.width, model.height, {}};
        image.pixels.reserve(model.colors.size());
        for (const uint8_t c : model.colors) image.pixels.push_back(by_color[c]);
        return image;
    };
    return {painted(color), painted(surface), brightest > 0.0f ? painted(glow) : Image{}, brightest > 0.0f ? brightest : 1.0f};
}

std::vector<std::byte> game_glb(const GameModel& model, const GamePictures& pictures, float glow_strength, float voxel_size) {
    GlbWriter glb;
    std::string textures, meshes, nodes, roots;
    for (const std::vector<std::byte>* png : {&pictures.color, &pictures.surface, &pictures.glow})
        if (!png->empty()) add_item(textures, "{\"sampler\":0,\"source\":" + std::to_string(glb.add_picture(*png)) + "}");
    const std::string look = "\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},\"metallicRoughnessTexture\":{\"index\":1}}" +
                             (pictures.glow.empty() ? std::string{} : ",\"emissiveTexture\":{\"index\":2},\"emissiveFactor\":[1,1,1],\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":" + number_text(glow_strength) + "}}");

    const auto primitive = [&](const TexturedMesh& mesh, int material) {
        std::vector<Vec3f> points, normals;
        std::vector<std::array<float, 2>> uvs;
        for (const Vec3f p : mesh.points) points.push_back(y_up(p) * voxel_size);
        for (const Vec3f n : mesh.normals) normals.push_back(y_up(n));
        for (const Uv uv : mesh.uvs) uvs.push_back({uv.x, uv.y});
        return glb.add_primitive(points, normals, uvs, mesh.indices, material);
    };
    int mesh_count = 0, node_count = 0;
    const auto add_node = [&](const std::string& members) {
        add_item(nodes, "{" + members + "}");
        return node_count++;
    };
    for (const GameObject& object : model.objects) {
        const int first = mesh_count;
        std::vector<int> shown;
        for (const GameLevel& level : object.levels) {
            std::string primitives;
            if (!level.solid.indices.empty()) add_item(primitives, primitive(level.solid, 0));
            if (!level.clear.indices.empty()) add_item(primitives, primitive(level.clear, 1));
            add_item(meshes, "{\"name\":" + json_text(object.places.front().name) + ",\"primitives\":[" + primitives + "]}");
            shown.push_back(first + static_cast<int>(shown.size()));
            ++mesh_count;
        }
        for (const GameObject::Place& place : object.places) {
            const Vec3f at = y_up(place.at) * voxel_size;
            const std::string where = "\"name\":" + json_text(place.name) + ",\"translation\":" + json_list(std::array{at.x, at.y, at.z});
            if (shown.size() == 1) {
                add_item(roots, std::to_string(add_node(where + ",\"mesh\":" + std::to_string(first))));
                continue;
            }
            std::string children;
            for (size_t level = 0; level < shown.size(); ++level) add_item(children, std::to_string(add_node("\"name\":" + json_text(name_of_level(place.name, level)) + ",\"mesh\":" + std::to_string(shown[level]))));
            add_item(roots, std::to_string(add_node(where + ",\"children\":[" + children + "]")));
        }
    }
    // Crisp up close, smooth from afar.
    const std::string scene = "\"scene\":0,\"scenes\":[{\"nodes\":[" + roots + "]}],\"nodes\":[" + nodes + "],\"meshes\":[" + meshes + "],\"samplers\":[{\"magFilter\":9728,\"minFilter\":9986,\"wrapS\":33071,\"wrapT\":33071}],\"textures\":[" + textures +
                              "],\"materials\":[{\"name\":\"voxels\"," + look + "},{\"name\":\"glass\"," + look + ",\"alphaMode\":\"BLEND\"}]";
    return glb.file(scene, pictures.glow.empty() ? std::vector<std::string>{} : std::vector<std::string>{"KHR_materials_emissive_strength"});
}

ObjFiles game_obj(const GameModel& model, const std::string& material_file, const std::string& color_file, const std::string& glow_file, float voxel_size) {
    ObjFiles out;
    out.model = "mtllib " + material_file + "\n";
    size_t used = 1;
    const auto triple = [](Vec3f v) { return number_text(v.x) + " " + number_text(v.y) + " " + number_text(v.z) + "\n"; };
    for (const GameObject& object : model.objects)
        for (const GameObject::Place& place : object.places)
            for (size_t level = 0; level < object.levels.size(); ++level) {
                std::string name = object.levels.size() == 1 ? place.name : name_of_level(place.name, level);
                std::replace_if(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) <= 0x20; }, '_');
                out.model += "o " + name + "\n";
                for (const auto& [mesh, material] : {std::pair{&object.levels[level].solid, "voxels"}, std::pair{&object.levels[level].clear, "glass"}}) {
                    if (mesh->indices.empty()) continue;
                    for (const Vec3f p : mesh->points) out.model += "v " + triple(y_up(p + place.at) * voxel_size);
                    for (const Uv uv : mesh->uvs) out.model += "vt " + number_text(uv.x) + " " + number_text(1.0f - uv.y) + "\n";
                    for (const Vec3f n : mesh->normals) out.model += "vn " + triple(y_up(n));
                    out.model += std::string("usemtl ") + material + "\n";
                    for (size_t i = 0; i < mesh->indices.size(); i += 3) {
                        out.model += "f";
                        for (size_t k = i; k < i + 3; ++k) {
                            const std::string v = std::to_string(mesh->indices[k] + used);
                            out.model += " " + v + "/" + v + "/" + v;
                        }
                        out.model += "\n";
                    }
                    used += mesh->points.size();
                }
            }
    const std::string look = "Kd 1 1 1\nKs 0 0 0\nillum 1\nmap_Kd " + color_file + "\n" + (glow_file.empty() ? "" : "Ke 1 1 1\nmap_Ke " + glow_file + "\n");
    out.material = "newmtl voxels\n" + look + "newmtl glass\nd 0.4\n" + look;
    return out;
}

}  // namespace vxl
