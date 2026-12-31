#include "gltf.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <limits>

#include "errors.hpp"
#include "material.hpp"

namespace vxl {
namespace {

// What a part of the data is for, and kinds of numbers, as glTF names them.
constexpr const char *kVertices = ",\"target\":34962", *kIndices = ",\"target\":34963";
constexpr int kFloat = 5126;

void append(std::vector<std::byte>& out, uint32_t value) {
    const auto bytes = std::as_bytes(std::span(&value, 1));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

uint32_t size_in_file(size_t bytes) {
    if (bytes > std::numeric_limits<uint32_t>::max()) throw InvalidArgument("the model is too large for a glTF file, which can hold 4 GB");
    return static_cast<uint32_t>(bytes);
}

}  // namespace

size_t length_of_character(std::string_view text) {
    const auto byte = [&](size_t i) { return static_cast<uint8_t>(text[i]); };
    const auto length = static_cast<size_t>(std::countl_one(byte(0)));
    if (length == 0) return 1;
    if (length == 1 || length > 4 || length > text.size()) return 0;
    uint32_t code = byte(0) & (0x7fu >> length);
    for (size_t i = 1; i < length; ++i) {
        if (byte(i) >> 6 != 2) return 0;
        code = code << 6 | (byte(i) & 0x3fu);
    }
    constexpr std::array<uint32_t, 5> kFirst{0, 0, 0x80, 0x800, 0x10000};
    const bool half_of_a_pair = code >= 0xd800 && code < 0xe000;
    return code < kFirst[length] || code > 0x10ffff || half_of_a_pair ? 0 : length;
}

std::string json_text(std::string_view text) {
    std::string out = "\"";
    for (size_t i = 0, length = 1; i < text.size(); i += std::max(length, size_t{1})) {
        const char c = text[i];
        length = length_of_character(text.substr(i));
        if (length == 0) {
            out += "\\ufffd";
        } else if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            std::array<char, 8> code{};
            std::snprintf(code.data(), code.size(), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
            out += code.data();
        } else {
            out += text.substr(i, length);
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
    size_in_file(data_.size() + bytes.size());
    add_item(views_, "{\"buffer\":0,\"byteOffset\":" + std::to_string(data_.size()) + ",\"byteLength\":" + std::to_string(bytes.size()) + target + "}");
    data_.insert(data_.end(), bytes.begin(), bytes.end());
    data_.resize((data_.size() + 3) / 4 * 4);
    return view_count_++;
}

int GlbWriter::add_accessor(std::span<const std::byte> bytes, const std::string& target, int type, size_t count, const std::string& shape, const std::string& extra) {
    const int view = add_view(bytes, target);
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
    return add_accessor(std::as_bytes(values), kVertices, kFloat, values.size(), "VEC3", extra);
}

int GlbWriter::add_pairs(std::span<const std::array<float, 2>> values) { return add_accessor(std::as_bytes(values), kVertices, kFloat, values.size(), "VEC2", ""); }
int GlbWriter::add_indices(std::span<const uint32_t> values) { return add_accessor(std::as_bytes(values), kIndices, 5125, values.size(), "SCALAR", ""); }

std::string GlbWriter::add_primitive(std::span<const Vec3f> points, std::span<const Vec3f> normals, std::span<const std::array<float, 2>> places, std::span<const uint32_t> indices, int material) {
    std::string attributes = "\"POSITION\":" + std::to_string(add_vectors(points, true));
    add_item(attributes, "\"NORMAL\":" + std::to_string(add_vectors(normals, false)));
    if (!places.empty()) add_item(attributes, "\"TEXCOORD_0\":" + std::to_string(add_pairs(places)));
    return "{\"attributes\":{" + attributes + "},\"indices\":" + std::to_string(add_indices(indices)) + ",\"material\":" + std::to_string(material) + "}";
}

std::string GlbWriter::add_steps(std::span<const float> times, std::span<const Vec3f> values) {
    const int input = add_accessor(std::as_bytes(times), "", kFloat, times.size(), "SCALAR", ",\"min\":" + json_list(times.first(1)) + ",\"max\":" + json_list(times.last(1)));
    const int output = add_accessor(std::as_bytes(values), "", kFloat, values.size(), "VEC3", "");
    return "{\"input\":" + std::to_string(input) + ",\"output\":" + std::to_string(output) + ",\"interpolation\":\"STEP\"}";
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
    out.reserve(28 + json.size() + data_.size());
    for (const uint32_t v : {0x46546c67u, 2u, size_in_file(28 + json.size() + data_.size()), size_in_file(json.size()), 0x4e4f534au}) append(out, v);
    const auto text = std::as_bytes(std::span(json));
    out.insert(out.end(), text.begin(), text.end());
    append(out, size_in_file(data_.size()));
    append(out, 0x004e4942u);
    out.insert(out.end(), data_.begin(), data_.end());
    return out;
}

}  // namespace vxl
