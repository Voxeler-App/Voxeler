#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

namespace vxl {

// Goes through the bytes of a file. Throws an Error where it ends too early.
template <typename Error>
class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> bytes) : bytes_(bytes) {}

    bool done() const { return at_ == bytes_.size(); }
    size_t remaining() const { return bytes_.size() - at_; }
    std::span<const std::byte> take(int64_t count, std::string_view what) {
        if (count < 0 || static_cast<uint64_t>(count) > remaining())
            throw Error("truncated " + std::string(what) + " at byte " + std::to_string(at_) + ": need " + std::to_string(count) + ", have " + std::to_string(remaining()));
        const auto part = bytes_.subspan(at_, static_cast<size_t>(count));
        at_ += static_cast<size_t>(count);
        return part;
    }
    template <typename T>
    T number(std::string_view what) {
        static_assert(std::endian::native == std::endian::little);
        T v{};
        std::memcpy(&v, take(sizeof(T), what).data(), sizeof(T));
        return v;
    }
    std::string text(int64_t count, std::string_view what) {
        const auto b = take(count, what);
        return {reinterpret_cast<const char*>(b.data()), b.size()};
    }

private:
    std::span<const std::byte> bytes_;
    size_t at_ = 0;
};

}  // namespace vxl
