#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "document.hpp"
#include "byte_reader.hpp"

namespace vxl {

// What the files of scenes have in common. All numbers are little endian.

// All models of a scene together, in memory.
inline constexpr size_t kMaxSceneBytes = size_t{1} << 31;

class SceneReader : public ByteReader<VoxFormatError> {
public:
    using ByteReader::ByteReader;

    int32_t i32(std::string_view what) { return number<int32_t>(what); }
    std::string string(std::string_view what) { return text(i32(what), what); }
    // Element count checked against the bytes left, so a corrupt count cannot trigger a huge allocation.
    int32_t count(int64_t min_element_bytes, std::string_view what);
    Dict dict(std::string_view what);
};

class SceneWriter {
public:
    template <typename T>
    void number(T value) {
        static_assert(std::endian::native == std::endian::little);
        raw(std::as_bytes(std::span(&value, 1)));
    }
    void i32(int32_t value) { number(value); }
    void raw(std::span<const std::byte> b) { out_.insert(out_.end(), b.begin(), b.end()); }
    void bytes(std::array<uint8_t, 4> b) { raw(std::as_bytes(std::span(b))); }
    void text(std::string_view s) { raw(std::as_bytes(std::span(s.data(), s.size()))); }
    void string(std::string_view s);
    void dict(const Dict& d);
    void count(size_t n) { i32(size_of(n)); }
    size_t position() const { return out_.size(); }
    void set_i32(size_t at, int32_t value) { std::memcpy(&out_[at], &value, sizeof(value)); }
    static int32_t size_of(size_t n);
    std::span<const std::byte> written() const { return out_; }
    std::vector<std::byte> take() && { return std::move(out_); }

private:
    std::vector<std::byte> out_;
};

// The byte that stands for a rotation in files.
uint8_t encode_rotation(const Rotation& r);
Rotation decode_rotation(uint8_t bits);

void insert_node(Document& doc, int id, SceneNode node);
template <typename Key>
void sort_by_frame(std::vector<Key>& keys) {
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.frame < b.frame; });
}
// Checks the scene graph, and drops what is not part of it.
void keep_reached_nodes(Document& doc);
void give_root_a_group(Document& doc);
// Nodes keep their numbers, unless the reader would refuse one.
Document with_low_ids(Document doc);

}  // namespace vxl
