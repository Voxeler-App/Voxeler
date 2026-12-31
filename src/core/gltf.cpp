#include "gltf.hpp"

#include <cstdio>

#include "material.hpp"

namespace vxl {
namespace {

void append(std::vector<std::byte>& out, uint32_t value) {
    const auto bytes = std::as_bytes(std::span(&value, 1));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

}  // namespace

std::string json_text(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            std::array<char, 8> code{};
            std::snprintf(code.data(), code.size(), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
            out += code.data();
        } else {
            out += c;
        }
    }
    return out + "\"";
}

void add_item(std::string& list, const std::string& item) { list += (list.empty() ? "" : ",") + item; }

std::string json_list(std::span<const float> values) {
    std::string out;
    for (const float v : values) add_item(out, number_text(v));
    return "[" + out + "]";
}

int GlbWriter::add_view(std::span<const std::byte> bytes, const std::string& target) {
    add_item(views_, "{\"buffer\":0,\"byteOffset\":" + std::to_string(data_.size()) + ",\"byteLength\":" + std::to_string(bytes.size()) + target + "}");
    data_.insert(data_.end(), bytes.begin(), bytes.end());
    data_.resize((data_.size() + 3) / 4 * 4);
    return view_count_++;
}

int GlbWriter::add_accessor(std::span<const std::byte> bytes, Kind kind, int type, size_t count, const std::string& shape, const std::string& extra) {
    const int view = add_view(bytes, ",\"target\":" + std::to_string(static_cast<int>(kind)));
    add_item(accessors_, "{\"bufferView\":" + std::to_string(view) + ",\"componentType\":" + std::to_string(type) + ",\"count\":" + std::to_string(count) + ",\"type\":\"" + shape + "\"" + extra + "}");
    return accessor_count_++;
}

int GlbWriter::add_vectors(std::span<const Vec3f> values, bool bounds) {
    std::string extra;
    if (bounds) {
        Vec3f low = values.front(), high = low;
        for (const Vec3f v : values) {
            low = min(low, v);
            high = max(high, v);
        }
        extra = ",\"min\":" + json_list(std::array{low.x, low.y, low.z}) + ",\"max\":" + json_list(std::array{high.x, high.y, high.z});
    }
    return add_accessor(std::as_bytes(values), Kind::Vertices, 5126, values.size(), "VEC3", extra);
}

int GlbWriter::add_pairs(std::span<const std::array<float, 2>> values) { return add_accessor(std::as_bytes(values), Kind::Vertices, 5126, values.size(), "VEC2", ""); }
int GlbWriter::add_indices(std::span<const uint32_t> values) { return add_accessor(std::as_bytes(values), Kind::Indices, 5125, values.size(), "SCALAR", ""); }

std::string GlbWriter::add_primitive(std::span<const Vec3f> points, std::span<const Vec3f> normals, std::span<const std::array<float, 2>> places, std::span<const uint32_t> indices, int material) {
    std::string attributes = "\"POSITION\":" + std::to_string(add_vectors(points, true));
    add_item(attributes, "\"NORMAL\":" + std::to_string(add_vectors(normals, false)));
    if (!places.empty()) add_item(attributes, "\"TEXCOORD_0\":" + std::to_string(add_pairs(places)));
    return "{\"attributes\":{" + attributes + "},\"indices\":" + std::to_string(add_indices(indices)) + ",\"material\":" + std::to_string(material) + "}";
}

int GlbWriter::add_picture(std::span<const std::byte> png) {
    add_item(images_, "{\"bufferView\":" + std::to_string(add_view(png, "")) + ",\"mimeType\":\"image/png\"}");
    return image_count_++;
}

std::vector<std::byte> GlbWriter::file(const std::string& scene, const std::vector<std::string>& extensions) const {
    std::string used;
    for (const std::string& e : extensions) add_item(used, json_text(e));
    std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Voxeler\"}," + (used.empty() ? std::string{} : "\"extensionsUsed\":[" + used + "],") + scene +
                       (images_.empty() ? std::string{} : ",\"images\":[" + images_ + "]") + ",\"accessors\":[" + accessors_ + "],\"bufferViews\":[" + views_ + "],\"buffers\":[{\"byteLength\":" + std::to_string(data_.size()) + "}]}";
    json.resize((json.size() + 3) / 4 * 4, ' ');
    std::vector<std::byte> out;
    for (const uint32_t v : {0x46546c67u, 2u, static_cast<uint32_t>(28 + json.size() + data_.size()), static_cast<uint32_t>(json.size()), 0x4e4f534au}) append(out, v);
    const auto text = std::as_bytes(std::span(json));
    out.insert(out.end(), text.begin(), text.end());
    append(out, static_cast<uint32_t>(data_.size()));
    append(out, 0x004e4942u);
    out.insert(out.end(), data_.begin(), data_.end());
    return out;
}

}  // namespace vxl
