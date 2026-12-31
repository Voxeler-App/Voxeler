#pragma once

#include <bit>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>

#include "errors.hpp"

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

// Reads the next number and moves past it.
inline std::optional<double> next_number(const char*& at) {
    char* end = nullptr;
    const double v = std::strtod(at, &end);
    if (end == at) return std::nullopt;
    at = end;
    return v;
}

// Goes through the text of a file, one line at a time.
class Lines {
public:
    explicit Lines(const std::string& text) : in_(text) {}
    bool next() {
        if (!read_line(line_)) return false;
        while (!line_.empty() && line_.back() == '\\') {
            line_.back() = ' ';
            std::string more;
            if (!read_line(more)) break;
            line_ += more;
        }
        while (!line_.empty() && std::isspace(static_cast<unsigned char>(line_.back()))) line_.pop_back();
        at_ = line_.c_str();
        return true;
    }
    std::string word() {
        skip_spaces();
        const char* start = at_;
        while (*at_ && !std::isspace(static_cast<unsigned char>(*at_))) ++at_;
        return {start, at_};
    }
    // Ends like a string of C, and is good until the next line.
    std::string_view rest() {
        skip_spaces();
        return {at_, static_cast<size_t>(line_.data() + line_.size() - at_)};
    }
    std::optional<double> number() { return next_number(at_); }
    // Only one that begins right here, since what comes after a space is something else.
    std::optional<long> whole() {
        if (std::isspace(static_cast<unsigned char>(*at_))) return std::nullopt;
        char* end = nullptr;
        const long v = std::strtol(at_, &end, 10);
        if (end == at_) return std::nullopt;
        at_ = end;
        return v;
    }
    bool take(char c) {
        if (*at_ != c) return false;
        ++at_;
        return true;
    }
    bool at_end() {
        skip_spaces();
        return *at_ == '\0';
    }
    [[noreturn]] void fail(const std::string& what) const { throw ImportError("line " + std::to_string(number_) + ": " + what); }

private:
    bool read_line(std::string& line) {
        if (!std::getline(in_, line)) return false;
        ++number_;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    }
    void skip_spaces() {
        while (std::isspace(static_cast<unsigned char>(*at_))) ++at_;
    }
    std::istringstream in_;
    std::string line_;
    const char* at_ = nullptr;
    int number_ = 0;
};

}  // namespace vxl
