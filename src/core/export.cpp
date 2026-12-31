#include "export.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "gltf.hpp"
#include "material.hpp"

namespace vxl {
namespace {

constexpr int64_t kMaxStripPixels = int64_t{1} << 27;

std::string linear(uint8_t v) { return number_text(std::pow(static_cast<float>(v) / 255.0f, 2.2f)); }

std::string material_json(size_t index, Rgba c, const Material& m) {
    const std::string rgb = linear(c.r) + "," + linear(c.g) + "," + linear(c.b);
    const bool metal = m.kind == MaterialKind::Metal, glass = m.kind == MaterialKind::Glass, light = m.kind == MaterialKind::Emissive;
    std::string out = "{\"name\":\"color " + std::to_string(index) + "\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[" + rgb + ",1],\"metallicFactor\":" +
                      (metal ? number_text(std::clamp(m.metalness, 0.0f, 1.0f)) : "0") + ",\"roughnessFactor\":" + (metal || glass ? number_text(std::clamp(m.roughness, 0.0f, 1.0f)) : "1") + "}";
    if (light) out += ",\"emissiveFactor\":[" + rgb + "],\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":" + number_text(radiance_of(m)) + "}}";
    if (glass) out += ",\"extensions\":{\"KHR_materials_transmission\":{\"transmissionFactor\":" + number_text(std::clamp(m.transparency, 0.0f, 1.0f)) + "},\"KHR_materials_ior\":{\"ior\":" + number_text(std::max(m.refraction, 1.0f)) + "}}";
    return out + "}";
}

}  // namespace

std::vector<std::byte> glb_bytes(const std::vector<Quad>& quads, const Palette& palette, const Materials& materials) {
    if (quads.empty()) throw InvalidArgument("there is nothing to export");
    std::map<uint8_t, std::vector<const Quad*>> by_color;
    for (const Quad& q : quads) by_color[q.color].push_back(&q);

    GlbWriter glb;
    std::string primitives, material_list;
    bool emissive = false, glass = false;
    int material_index = 0;
    const auto y_up = [](Vec3i p) { return Vec3f{static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(-p.y)}; };
    for (const auto& [color, faces] : by_color) {
        std::vector<Vec3f> points, normals;
        std::vector<uint32_t> indices;
        for (const Quad* q : faces) {
            for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(static_cast<uint32_t>(points.size()) + k);
            for (const Vec3i c : q->corners) {
                points.push_back(y_up(c));
                normals.push_back(y_up(q->normal));
            }
        }
        const std::string comma = primitives.empty() ? "" : ",";
        const int point_accessor = glb.add_vectors(points, true), normal_accessor = glb.add_vectors(normals, false), index_accessor = glb.add_indices(indices);
        primitives += comma + "{\"attributes\":{\"POSITION\":" + std::to_string(point_accessor) + ",\"NORMAL\":" + std::to_string(normal_accessor) + "},\"indices\":" + std::to_string(index_accessor) + ",\"material\":" + std::to_string(material_index++) + "}";
        const Material m = material_from(materials[color]);
        emissive |= m.kind == MaterialKind::Emissive;
        glass |= m.kind == MaterialKind::Glass;
        material_list += comma + material_json(color, palette[color], m);
    }
    std::vector<std::string> extensions;
    if (emissive) extensions.push_back("KHR_materials_emissive_strength");
    if (glass) extensions.insert(extensions.end(), {"KHR_materials_transmission", "KHR_materials_ior"});
    return glb.file("\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],\"meshes\":[{\"primitives\":[" + primitives + "]}],\"materials\":[" + material_list + "]", extensions);
}

Image slice_strip(const VoxelModel& model, const Palette& palette) {
    const Vec3i size = model.size();
    if (volume(size) > kMaxStripPixels) throw InvalidArgument("the object is too large for one picture of all its slices");
    Image out{size.x, size.y * size.z, {}};
    out.pixels.resize(static_cast<size_t>(size.x) * static_cast<size_t>(size.y) * static_cast<size_t>(size.z));
    for_each_voxel(model, [&](Vec3i p, uint8_t c) {
        const int row = p.z * size.y + size.y - 1 - p.y;
        out.pixels[static_cast<size_t>(row) * static_cast<size_t>(size.x) + static_cast<size_t>(p.x)] = {palette[c].r, palette[c].g, palette[c].b, 255};
    });
    return out;
}

}  // namespace vxl
