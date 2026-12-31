#include "voxeler.h"

#include <cmath>
#include <string>
#include <type_traits>
#include <vector>

#include "core/errors.hpp"
#include "core/game_export.hpp"
#include "core/vox_io.hpp"

struct VxlScene {
    vxl::GameModel model;  // in meters, y up
    vxl::GameTextures textures;
    std::vector<VxlPlace> places;
    std::vector<std::vector<VxlStand>> stands;  // of each place
};

namespace {

using namespace vxl;

// They are handed out as plain numbers.
static_assert(sizeof(Vec3f) == 3 * sizeof(float) && std::is_standard_layout_v<Vec3f>);
static_assert(sizeof(Uv) == 2 * sizeof(float) && std::is_standard_layout_v<Uv>);
static_assert(sizeof(Rgba) == 4 && std::is_standard_layout_v<Rgba>);

thread_local std::string problem;

void check(const VxlOptions& o) {
    if (!std::isfinite(o.voxel_size) || o.voxel_size <= 0.0f) throw InvalidArgument("the size of a voxel must be above 0");
    if (!(o.detail > 0.0f && o.detail <= 1.0f)) throw InvalidArgument("the detail must be above 0, and 1 at most");
    if (o.texels < 1 || o.texels > 8) throw InvalidArgument("texels per voxel must be 1 to 8");
    if (o.pivot < VXL_PIVOT_FEET || o.pivot > VXL_PIVOT_SCENE) throw InvalidArgument("unknown pivot");
    if (o.rate < 0) throw InvalidArgument("the speed of the animation must not be below 0");
}

void to_engine(TexturedMesh& mesh, float voxel_size) {
    for (Vec3f& p : mesh.points) p = y_up(p) * voxel_size;
    for (Vec3f& n : mesh.normals) n = y_up(n);
}

std::unique_ptr<VxlScene> opened(std::span<const std::byte> bytes, const VxlOptions& options) {
    check(options);
    const StopFlag never{false};
    Document doc = read_scene(bytes);
    if (options.rate > 0) doc = with_frame_rate(std::move(doc), options.rate);
    constexpr std::array kPivots{Pivot::Feet, Pivot::Center, Pivot::Scene};
    auto out = std::make_unique<VxlScene>();
    out->model = with_pivot(game_model(doc, 0, {options.detail, options.levels, options.texels, options.separate != 0, options.animated != 0}, never), kPivots[static_cast<size_t>(options.pivot)]);
    out->textures = textures_of(out->model, doc.palette, *doc.materials);
    for (size_t object = 0; object < out->model.objects.size(); ++object) {
        GameObject& o = out->model.objects[object];
        for (GameLevel& level : o.levels) {
            to_engine(level.solid, options.voxel_size);
            to_engine(level.clear, options.voxel_size);
            level.error *= options.voxel_size;
        }
        for (const GameObject::Place& place : o.places) {
            std::vector<VxlStand>& stands = out->stands.emplace_back();
            for (const GameObject::Stand& s : place.stands) {
                const Vec3f at = y_up(s.at) * options.voxel_size;
                stands.push_back({static_cast<float>(s.frame) / static_cast<float>(out->model.rate), {at.x, at.y, at.z}, s.shown ? 1 : 0});
            }
            out->places.push_back({place.name.c_str(), place.node, static_cast<int32_t>(object), stands.data(), static_cast<int32_t>(stands.size())});
        }
    }
    return out;
}

template <typename T>
const T* item(const std::vector<T>& all, int32_t i) {
    return i >= 0 && static_cast<size_t>(i) < all.size() ? &all[static_cast<size_t>(i)] : nullptr;
}

const GameLevel* level_of(const VxlScene* scene, int32_t object, int32_t level) {
    const GameObject* o = item(scene->model.objects, object);
    return o ? item(o->levels, level) : nullptr;
}

}  // namespace

VxlOptions vxl_usual_options(void) { return {0.1f, 1.0f, 1, 1, VXL_PIVOT_FEET, 1, 1, 0}; }

VxlScene* vxl_open(const void* bytes, size_t size, const VxlOptions* options) {
    problem.clear();
    try {
        return opened({static_cast<const std::byte*>(bytes), size}, *options).release();
    } catch (const std::exception& e) {
        problem = e.what();
        return nullptr;
    }
}

const char* vxl_problem(void) { return problem.c_str(); }
void vxl_close(VxlScene* scene) { delete scene; }

int32_t vxl_object_count(const VxlScene* scene) { return static_cast<int32_t>(scene->model.objects.size()); }

VxlMesh vxl_mesh(const VxlScene* scene, int32_t object, int32_t level, int32_t glass) {
    const GameLevel* l = level_of(scene, object, level);
    if (!l) return {};
    const TexturedMesh& m = glass ? l->clear : l->solid;
    if (m.indices.empty()) return {};
    return {&m.points[0].x, &m.normals[0].x, &m.uvs[0].x, m.indices.data(), static_cast<uint32_t>(m.points.size()), static_cast<uint32_t>(m.indices.size())};
}

float vxl_error(const VxlScene* scene, int32_t object, int32_t level) {
    const GameLevel* l = level_of(scene, object, level);
    return l ? l->error : 0.0f;
}

int32_t vxl_place_count(const VxlScene* scene) { return static_cast<int32_t>(scene->places.size()); }
VxlPlace vxl_place(const VxlScene* scene, int32_t place) {
    const VxlPlace* p = item(scene->places, place);
    return p ? *p : VxlPlace{};
}
float vxl_duration(const VxlScene* scene) { return scene->model.frames > 1 ? static_cast<float>(scene->model.frames) / static_cast<float>(scene->model.rate) : 0.0f; }

VxlImage vxl_image(const VxlScene* scene, int32_t which) {
    const GameTextures& t = scene->textures;
    const Image& image = which == VXL_COLOR ? t.color : (which == VXL_SURFACE ? t.surface : t.glow);
    if (which < VXL_COLOR || which > VXL_GLOW || image.pixels.empty()) return {};
    return {&image.pixels[0].r, image.width, image.height};
}
float vxl_glow_strength(const VxlScene* scene) { return scene->textures.glow_strength; }
