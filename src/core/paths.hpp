#pragma once

#include <filesystem>
#include <string>

namespace vxl {

inline std::string to_utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}
inline std::filesystem::path from_utf8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

}  // namespace vxl
