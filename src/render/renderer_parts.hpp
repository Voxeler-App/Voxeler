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
inline constexpr const char* kFilesList = "files.txt";  // in the folder of a part, tells which version it is

struct RendererFile {
    uint64_t bytes = 0;
    std::string checksum;  // SHA-256
    std::string address;

    std::string name() const { return address.substr(address.rfind('/') + 1); }
};

// From lines of "part size checksum address".
std::vector<RendererPart> parts_in(std::string_view list);
std::vector<RendererFile> files_in(const RendererPart& part);
// Those made for this kind of computer.
std::string_view renderer_list();
// Of every kind of computer.
std::array<std::string_view, 3> renderer_lists();
const std::vector<RendererPart>& renderer_parts();
const RendererPart* renderer_part(std::string_view name);
std::string_view fetch_script();

// The Python among the parts in `renderers`.
std::filesystem::path python_in(const std::filesystem::path& renderers);
// Whether `folder` has exactly this version of the part.
bool has_part(const std::filesystem::path& folder, const RendererPart& part);

}  // namespace vxl
