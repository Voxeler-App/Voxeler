#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "format/vec.hpp"

namespace vxl {

// Builds a binary glTF 2.0 file.
class GlbWriter {
public:
    // Triangles of one material, which is given by its number. `places` on its pictures may be empty. Returns the member of a mesh.
    std::string add_primitive(std::span<const Vec3f> points, std::span<const Vec3f> normals, std::span<const std::array<float, 2>> places, std::span<const uint32_t> indices, int material);
    // Values that hold until the next time, in seconds. Returns a sampler of an animation.
    std::string add_steps(std::span<const float> times, std::span<const Vec3f> values);
    int add_picture(std::span<const std::byte> png);  // returns the image
    // `scene` holds the members about nodes, meshes and materials.
    std::vector<std::byte> file(const std::string& scene, const std::vector<std::string>& extensions) const;

private:
    int add_vectors(std::span<const Vec3f> values, bool bounds);  // these return the accessor
    int add_pairs(std::span<const std::array<float, 2>> values);
    int add_indices(std::span<const uint32_t> values);
    int add_view(std::span<const std::byte> bytes, const std::string& target);
    int add_accessor(std::span<const std::byte> bytes, const std::string& target, int type, size_t count, const std::string& shape, const std::string& extra);

    std::vector<std::byte> data_;
    std::string views_, accessors_, images_;
    int view_count_ = 0, accessor_count_ = 0, image_count_ = 0;
};

// How many bytes the UTF-8 character at the start takes, or 0 when it is none. The text must not be empty.
size_t length_of_character(std::string_view text);
std::string json_text(std::string_view text);  // quoted
void add_item(std::string& list, const std::string& item);  // with a comma in between
std::string json_list(std::span<const float> values);

}  // namespace vxl
