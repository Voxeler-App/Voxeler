#pragma once

#include <cctype>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include "errors.hpp"

namespace vxl {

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
