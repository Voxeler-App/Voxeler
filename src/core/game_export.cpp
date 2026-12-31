#include "game_export.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "format/parallel.hpp"
#include "format/scene_io.hpp"
#include "gltf.hpp"
#include "material.hpp"

namespace vxl {
namespace {

// One body of an object before it gets its texture.
struct Part {
    size_t object = 0;
    bool clear = false;
    std::vector<TriangleMesh> levels;
    std::vector<float> errors;  // of each level
};

double area_of(const TriangleMesh& mesh) {
    double sum = 0.0;
    for (const auto& [a, b, c] : mesh.triangles) sum += static_cast<double>(length(cross(mesh.points[b] - mesh.points[a], mesh.points[c] - mesh.points[a]))) / 2.0;
    return sum;
}

void make_levels(Part& part, const TriangleMesh& surface, const GameOptions& options, const StopFlag& stop) {
    Reducer reducer(surface, stop);
    reducer.flatten();
    const auto exact = static_cast<double>(reducer.triangles());
    for (int level = 0; level < options.levels; ++level) {
        if (options.detail < 1.0f || level > 0) reducer.reduce_to(static_cast<size_t>(exact * std::clamp(options.detail, 0.0f, 1.0f) / (1 << level)));
        part.levels.push_back(reducer.mesh());
        part.errors.push_back(static_cast<float>(reducer.error()));
    }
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

void move_places(GameObject& object, Vec3f by) {
    for (GameObject::Place& place : object.places)
        for (GameObject::Stand& stand : place.stands) stand.at = stand.at + by;
}

// Everything keeps its place, but one mesh for the whole scene has its pivot at zero. Its other frames follow the first.
void move_pivots(std::vector<GameObject>& objects, bool separate, const std::vector<Vec3f>& to) {
    for (size_t i = 0; i < objects.size(); ++i) {
        GameObject& object = objects[i];
        for (GameLevel& level : object.levels)
            for (TexturedMesh* mesh : {&level.solid, &level.clear})
                for (Vec3f& p : mesh->points) p = p - to[i];
        object.scene_pivot = object.scene_pivot - to[i];
        move_places(object, separate ? to[i] : to[i] - to.front());
    }
}

// Frames at which something may change.
std::set<int> key_frames(const Document& doc) {
    std::set<int> out{0};
    for (const auto& [id, node] : doc.nodes) {
        if (const auto* t = std::get_if<TransformNode>(&node))
            for (const TransformKey& k : t->keys) out.insert(k.frame);
        if (const auto* s = std::get_if<ShapeNode>(&node))
            for (const ModelKey& k : s->keys) out.insert(k.frame);
    }
    return out;
}

// What one mesh shows: models, each turned and moved.
using Look = std::vector<std::tuple<int, uint8_t, int, int, int>>;

struct Actor {
    int node = 0;
    Vec3i at;
    std::vector<Instance> instances;
};

std::vector<Actor> actors_at(const Document& doc, int frame, bool separate) {
    std::vector<Instance> shown = flatten(doc, frame);
    std::erase_if(shown, [](const Instance& i) { return !i.visible; });
    if (shown.empty()) return {};
    if (!separate) return {{kRootNode, {}, std::move(shown)}};
    std::vector<Actor> out;
    for (Instance& i : shown) {
        const Vec3i at = std::exchange(i.transform.translation, {});
        out.push_back({i.node, at, {i}});
    }
    return out;
}

Look look_of(const Actor& actor) {
    Look out;
    for (const Instance& i : actor.instances) out.emplace_back(i.model, encode_rotation(i.transform.rotation), i.transform.translation.x, i.transform.translation.y, i.transform.translation.z);
    return out;
}

struct Cast {
    std::vector<GameObject> objects;  // without their meshes
    std::vector<BrickMap> maps;       // the voxels of each
};

Cast cast_of(const Document& doc, int frame, const GameOptions& options, const StopFlag& stop) {
    Cast out;
    std::map<Look, size_t> looks;
    std::map<std::pair<size_t, int>, size_t> places;  // by object and node
    std::map<int, size_t> shown;                      // the object that shows each node now
    const std::map<int, std::string> names = options.separate ? node_labels(doc) : std::map<int, std::string>{{kRootNode, "model"}};
    for (const int key : options.animated ? key_frames(doc) : std::set{frame}) {
        go_on_unless(stop);
        const int start = options.animated ? key : 0;
        std::map<int, size_t> next;
        for (const Actor& actor : actors_at(doc, key, options.separate)) {
            const auto [look, new_look] = looks.try_emplace(look_of(actor), out.objects.size());
            if (new_look) {
                out.objects.emplace_back();
                out.maps.push_back(brickmap_of_instances(doc, actor.instances));
            }
            GameObject& object = out.objects[look->second];
            const Vec3f at = to_float(actor.at);
            const auto [place, new_place] = places.try_emplace({look->second, actor.node}, object.places.size());
            if (new_place) object.places.push_back({names.at(actor.node), actor.node, start > 0 ? std::vector{GameObject::Stand{0, at, false}} : std::vector<GameObject::Stand>{}});
            std::vector<GameObject::Stand>& stands = object.places[place->second].stands;
            if (stands.empty() || !stands.back().shown || stands.back().at != at) stands.push_back({start, at, true});
            next.emplace(actor.node, look->second);
        }
        for (const auto& [node, object] : shown) {
            const auto still = next.find(node);
            if (still != next.end() && still->second == object) continue;
            std::vector<GameObject::Stand>& stands = out.objects[object].places[places.at({object, node})].stands;
            stands.push_back({start, stands.back().at, false});
        }
        shown = std::move(next);
    }
    return out;
}

size_t sum_shown(const GameModel& model, int frame, const std::function<size_t(const GameObject&)>& of) {
    size_t sum = 0;
    for (const GameObject& o : model.objects) sum += of(o) * static_cast<size_t>(std::count_if(o.places.begin(), o.places.end(), [&](const GameObject::Place& p) { return p.stand(frame).shown; }));
    return sum;
}

std::string name_of_level(const std::string& name, size_t level) { return name + "_LOD" + std::to_string(level); }

}  // namespace

GameModel game_model(const Document& doc, int frame, const GameOptions& options, const StopFlag& stop) {
    if (options.levels < 1 || options.levels > 8) throw InvalidArgument("levels of detail must be 1 to 8");
    GameModel out;
    auto [objects, maps] = cast_of(doc, frame, options, stop);
    if (options.animated) {
        out.frames = last_frame(doc) + 1;
        out.rate = frame_rate(doc);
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
        make_levels(part, surface, options, stop);
    });
    go_on_unless(stop);

    std::vector<TextureSource> sources;
    for (Part& part : parts) {
        GameObject& object = objects[part.object];
        object.levels.resize(static_cast<size_t>(options.levels));
        object.plain_triangles += static_cast<size_t>(std::llround(areas[static_cast<size_t>(&part - parts.data())] * 2.0));
        for (size_t level = 0; level < part.errors.size(); ++level) object.levels[level].error = std::max(object.levels[level].error, part.errors[level]);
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
        GameLevel& level = objects[part.object].levels[i % levels];
        (part.clear ? level.clear : level.solid) = std::move(flat.meshes[i]);
    }
    for (size_t i = 0; i < objects.size(); ++i) objects[i].scene_pivot = -to_float(maps[i].origin);
    std::erase_if(objects, [](const GameObject& o) { return o.levels.front().triangles() == 0; });
    const Vec3f shared = options.separate ? Vec3f{} : objects.front().scene_pivot;
    std::vector<Vec3f> feet;
    for (GameObject& object : objects) {
        move_places(object, shared - object.scene_pivot);
        const auto [low, high] = bounds_of(object);
        feet.push_back({(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f, low.z});
    }
    move_pivots(objects, options.separate, feet);
    out.objects = std::move(objects);
    out.separate = options.separate;
    return out;
}

GameModel with_pivot(GameModel model, Pivot pivot) {
    if (pivot == Pivot::Feet) return model;
    std::vector<Vec3f> to;
    for (const GameObject& object : model.objects) to.push_back(pivot == Pivot::Scene ? object.scene_pivot : Vec3f{0.0f, 0.0f, bounds_of(object).second.z * 0.5f});
    move_pivots(model.objects, model.separate, to);
    return model;
}

const GameObject::Stand& GameObject::Place::stand(int frame) const {
    size_t i = 0;
    while (i + 1 < stands.size() && stands[i + 1].frame <= frame) ++i;
    return stands[i];
}

size_t triangles_of(const GameModel& model, size_t level, int frame) {
    return sum_shown(model, frame, [&](const GameObject& o) { return o.levels.at(level).triangles(); });
}
size_t plain_triangles_of(const GameModel& model, int frame) {
    return sum_shown(model, frame, [](const GameObject& o) { return o.plain_triangles; });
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
    std::string channels, samplers;
    int sampler_count = 0;
    const auto in_file = [&](Vec3f at) { return y_up(at) * voxel_size; };
    const auto list = [](Vec3f v) { return json_list(std::array{v.x, v.y, v.z}); };
    // Only what changes. The last value is there again at the end, which gives the last frame its time.
    const auto animate = [&](int node, const GameObject::Place& place) {
        for (const auto& [path, value] : {std::pair<const char*, std::function<Vec3f(const GameObject::Stand&)>>{"translation", [&](const auto& s) { return in_file(s.at); }},
                                          std::pair<const char*, std::function<Vec3f(const GameObject::Stand&)>>{"scale", [](const auto& s) { return s.shown ? Vec3f{1.0f, 1.0f, 1.0f} : Vec3f{}; }}}) {
            std::vector<float> times;
            std::vector<Vec3f> values;
            const auto add = [&](int frame, Vec3f v) {
                times.push_back(static_cast<float>(frame) / static_cast<float>(model.rate));
                values.push_back(v);
            };
            for (const GameObject::Stand& stand : place.stands)
                if (values.empty() || values.back() != value(stand)) add(stand.frame, value(stand));
            if (values.size() == 1) continue;
            add(model.frames, values.back());
            add_item(samplers, glb.add_steps(times, values));
            add_item(channels, "{\"sampler\":" + std::to_string(sampler_count++) + ",\"target\":{\"node\":" + std::to_string(node) + ",\"path\":\"" + path + "\"}}");
        }
    };
    std::map<int, int> place_counts;
    for (const GameObject& object : model.objects)
        for (const GameObject::Place& place : object.places) ++place_counts[place.node];
    std::map<int, std::string> looks, names;  // of what has several places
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
            const bool alone = place_counts.at(place.node) == 1;
            const std::string name = alone ? place.name : place.name + "_frame" + std::to_string(std::find_if(place.stands.begin(), place.stands.end(), [](const auto& s) { return s.shown; })->frame);
            const GameObject::Stand& first_stand = place.stands.front();
            std::string content = ",\"mesh\":" + std::to_string(first);
            if (shown.size() > 1) {
                std::string children;
                for (size_t level = 0; level < shown.size(); ++level) add_item(children, std::to_string(add_node("\"name\":" + json_text(name_of_level(name, level)) + ",\"mesh\":" + std::to_string(shown[level]))));
                content = ",\"children\":[" + children + "]";
            }
            const int node = add_node("\"name\":" + json_text(name) + ",\"translation\":" + list(in_file(first_stand.at)) + (first_stand.shown ? "" : ",\"scale\":[0,0,0]") + content);
            add_item(alone ? roots : looks[place.node], std::to_string(node));
            names[place.node] = place.name;
            animate(node, place);
        }
    }
    for (const auto& [node, children] : looks) add_item(roots, std::to_string(add_node("\"name\":" + json_text(names.at(node)) + ",\"children\":[" + children + "]")));
    const std::string animation = channels.empty() ? "" : ",\"animations\":[{\"name\":\"animation\",\"channels\":[" + channels + "],\"samplers\":[" + samplers + "]}]";
    // Crisp up close, smooth from afar.
    const std::string scene = "\"scene\":0,\"scenes\":[{\"nodes\":[" + roots + "]}],\"nodes\":[" + nodes + "],\"meshes\":[" + meshes + "],\"samplers\":[{\"magFilter\":9728,\"minFilter\":9986,\"wrapS\":33071,\"wrapT\":33071}],\"textures\":[" + textures +
                              "],\"materials\":[{\"name\":\"voxels\"," + look + "},{\"name\":\"glass\"," + look + ",\"alphaMode\":\"BLEND\"}]" + animation;
    return glb.file(scene, pictures.glow.empty() ? std::vector<std::string>{} : std::vector<std::string>{"KHR_materials_emissive_strength"});
}

ObjFiles game_obj(const GameModel& model, const std::string& material_file, const std::string& color_file, const std::string& glow_file, float voxel_size) {
    if (model.frames > 1) throw InvalidArgument("an OBJ file cannot hold an animation");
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
                    for (const Vec3f p : mesh->points) out.model += "v " + triple(y_up(p + place.stands.front().at) * voxel_size);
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
