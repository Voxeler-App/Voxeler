#include "export.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "material.hpp"

namespace vxl {
namespace {

template <typename T>
void append(std::vector<std::byte>& out, const T& value) {
    const auto* first = reinterpret_cast<const std::byte*>(&value);
    out.insert(out.end(), first, first + sizeof(T));
}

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

std::vector<std::byte> glb_bytes(const std::vector<Quad>& quads, const Palette& palette, const std::array<Dict, 256>& materials) {
    if (quads.empty()) throw InvalidArgument("there is nothing to export");
    std::map<uint8_t, std::vector<const Quad*>> by_color;
    for (const Quad& q : quads) by_color[q.color].push_back(&q);

    std::vector<std::byte> data;
    std::string views, accessors, primitives, material_list, extensions;
    int accessor = 0;
    const auto comma = [](std::string& s) { s += s.empty() ? "" : ","; };
    const auto add_accessor = [&](size_t start, int target, int type, size_t count, const std::string& shape, const std::string& extra) {
        comma(views);
        views += "{\"buffer\":0,\"byteOffset\":" + std::to_string(start) + ",\"byteLength\":" + std::to_string(data.size() - start) + ",\"target\":" + std::to_string(target) + "}";
        comma(accessors);
        accessors += "{\"bufferView\":" + std::to_string(accessor) + ",\"componentType\":" + std::to_string(type) + ",\"count\":" + std::to_string(count) + ",\"type\":\"" + shape + "\"" + extra + "}";
        return accessor++;
    };
    bool emissive = false, glass = false;
    int material_index = 0;
    for (const auto& [color, faces] : by_color) {
        Vec3f low{1e9f, 1e9f, 1e9f}, high = -low;
        const auto y_up = [](Vec3i p) { return Vec3f{static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(-p.y)}; };
        const size_t positions = data.size();
        for (const Quad* q : faces)
            for (const Vec3i c : q->corners) {
                const Vec3f p = y_up(c);
                low = min(low, p);
                high = max(high, p);
                append(data, p);
            }
        const auto triple = [](Vec3f v) { return "[" + number_text(v.x) + "," + number_text(v.y) + "," + number_text(v.z) + "]"; };
        const int position_accessor = add_accessor(positions, 34962, 5126, faces.size() * 4, "VEC3", ",\"min\":" + triple(low) + ",\"max\":" + triple(high));
        const size_t normals = data.size();
        for (const Quad* q : faces)
            for (int i = 0; i < 4; ++i) append(data, y_up(q->normal));
        const int normal_accessor = add_accessor(normals, 34962, 5126, faces.size() * 4, "VEC3", "");
        const size_t indices = data.size();
        for (uint32_t i = 0; i < faces.size(); ++i)
            for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) append(data, i * 4u + k);
        const int index_accessor = add_accessor(indices, 34963, 5125, faces.size() * 6, "SCALAR", "");
        comma(primitives);
        primitives += "{\"attributes\":{\"POSITION\":" + std::to_string(position_accessor) + ",\"NORMAL\":" + std::to_string(normal_accessor) + "},\"indices\":" + std::to_string(index_accessor) + ",\"material\":" + std::to_string(material_index++) + "}";
        const Material m = material_from(materials[color]);
        emissive |= m.kind == MaterialKind::Emissive;
        glass |= m.kind == MaterialKind::Glass;
        comma(material_list);
        material_list += material_json(color, palette[color], m);
    }
    if (emissive) extensions += "\"KHR_materials_emissive_strength\"";
    if (glass) extensions += std::string(extensions.empty() ? "" : ",") + "\"KHR_materials_transmission\",\"KHR_materials_ior\"";

    std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Voxeler\"}," + (extensions.empty() ? std::string{} : "\"extensionsUsed\":[" + extensions + "],") +
                       "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],\"meshes\":[{\"primitives\":[" + primitives + "]}],\"materials\":[" + material_list + "],\"accessors\":[" + accessors +
                       "],\"bufferViews\":[" + views + "],\"buffers\":[{\"byteLength\":" + std::to_string(data.size()) + "}]}";
    while (json.size() % 4 != 0) json += ' ';
    std::vector<std::byte> out;
    append(out, uint32_t{0x46546c67u});
    append(out, uint32_t{2});
    append(out, static_cast<uint32_t>(12 + 8 + json.size() + 8 + data.size()));
    append(out, static_cast<uint32_t>(json.size()));
    append(out, uint32_t{0x4e4f534au});
    for (const char c : json) out.push_back(static_cast<std::byte>(c));
    append(out, static_cast<uint32_t>(data.size()));
    append(out, uint32_t{0x004e4942u});
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

Image layer_strip(const VoxelModel& model, const Palette& palette) {
    const Vec3i size = model.size();
    Image out{size.x, size.y * size.z, {}};
    out.pixels.resize(static_cast<size_t>(size.x) * static_cast<size_t>(size.y) * static_cast<size_t>(size.z));
    for_each_voxel(model, [&](Vec3i p, uint8_t c) {
        const int row = p.z * size.y + size.y - 1 - p.y;
        out.pixels[static_cast<size_t>(row) * static_cast<size_t>(size.x) + static_cast<size_t>(p.x)] = {palette[c].r, palette[c].g, palette[c].b, 255};
    });
    return out;
}

}  // namespace vxl
