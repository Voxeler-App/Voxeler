#pragma once

#include <filesystem>
#include <string>

namespace vxl {

inline std::string to_utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}
// Lowercase, with its dot.
inline std::string extension_of(const std::filesystem::path& p) {
    std::string e = to_utf8(p.extension());
    for (char& c : e)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return e;
}
// Scenes are saved in no other files. What else can be opened is imported.
inline bool is_save_file(const std::filesystem::path& p) { return extension_of(p) == ".vxlr"; }
inline std::filesystem::path from_utf8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

}  // namespace vxl
