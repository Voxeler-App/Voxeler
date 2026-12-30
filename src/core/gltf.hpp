#pragma once

#include <cstddef>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "vec.hpp"

namespace vxl {

// Builds a binary glTF 2.0 file.
class GlbWriter {
public:
    enum class Kind { Vertices = 34962, Indices = 34963 };

    int add_vectors(std::span<const Vec3f> values, bool bounds);  // these return the accessor
    int add_pairs(std::span<const std::array<float, 2>> values);
    int add_indices(std::span<const uint32_t> values);
    int add_picture(std::span<const std::byte> png);  // returns the image
    // `scene` holds the members about nodes, meshes and materials.
    std::vector<std::byte> file(const std::string& scene, const std::vector<std::string>& extensions) const;

private:
    int add_view(std::span<const std::byte> bytes, const std::string& target);
    int add_accessor(std::span<const std::byte> bytes, Kind kind, int type, size_t count, const std::string& shape, const std::string& extra);

    std::vector<std::byte> data_;
    std::string views_, accessors_, images_;
    int view_count_ = 0, accessor_count_ = 0, image_count_ = 0;
};

std::string json_text(std::string_view text);  // quoted
std::string json_list(std::span<const float> values);

}  // namespace vxl
