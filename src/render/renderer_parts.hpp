#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The other renderers are not inside the app itself. Each is a folder, downloaded by one script or part of a release.
namespace vxl {

struct RendererPart {
    std::string name;
    uint64_t bytes = 0;  // to download
    std::string files;   // which ones exactly, so that another version is noticed
};
inline constexpr const char* kPythonPart = "python";  // needed by all others

// From lines of "part size checksum address".
std::vector<RendererPart> parts_in(std::string_view list);
// Those made for this kind of computer.
std::string_view renderer_list();
// Of every kind of computer.
std::array<std::string_view, 3> renderer_lists();
const std::vector<RendererPart>& renderer_parts();
const RendererPart* renderer_part(std::string_view name);
std::string_view fetch_script();

// Whether `folder` has exactly this version of the part.
bool has_part(const std::filesystem::path& folder, const RendererPart& part);

}  // namespace vxl
