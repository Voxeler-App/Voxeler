#include "renderer_parts.hpp"

#include <algorithm>
#include <sstream>

#include "core/errors.hpp"
#include "core/vox_io.hpp"
#include "generated/fetch_renderers_sh.hpp"
#include "generated/renderers_linux_txt.hpp"
#include "generated/renderers_txt.hpp"
#include "generated/renderers_windows_txt.hpp"

namespace vxl {

std::vector<RendererPart> parts_in(std::string_view list) {
    std::vector<RendererPart> out;
    std::istringstream lines{std::string(list)};
    for (std::string line; std::getline(lines, line);) {
        if (line.empty() || line.front() == '#') continue;
        std::istringstream words(line);
        std::string name;
        uint64_t bytes = 0;
        if (!(words >> name >> bytes)) throw ImportError("a line in the list of renderers is damaged: " + line);
        auto part = std::find_if(out.begin(), out.end(), [&](const RendererPart& p) { return p.name == name; });
        if (part == out.end()) part = out.insert(out.end(), {name, 0, {}});
        part->bytes += bytes;
        part->files += line + "\n";
    }
    return out;
}

std::vector<RendererFile> files_in(const RendererPart& part) {
    std::vector<RendererFile> out;
    std::istringstream lines(part.files);
    for (std::string line; std::getline(lines, line);) {
        std::istringstream words(line);
        std::string name;
        RendererFile file;
        if (!(words >> name >> file.bytes >> file.checksum >> file.address)) throw ImportError("a line in the list of renderers is damaged: " + line);
        out.push_back(std::move(file));
    }
    return out;
}

std::string_view renderer_list() {
#if defined(__APPLE__) && defined(__aarch64__)
    return renderers_txt;
#elif defined(__linux__) && defined(__x86_64__)
    return renderers_linux_txt;
#elif defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64))
    return renderers_windows_txt;
#else
    return {};
#endif
}

std::array<std::string_view, 3> renderer_lists() { return {renderers_txt, renderers_linux_txt, renderers_windows_txt}; }

const std::vector<RendererPart>& renderer_parts() {
    static const std::vector<RendererPart> parts = parts_in(renderer_list());
    return parts;
}

const RendererPart* renderer_part(std::string_view name) {
    const auto& parts = renderer_parts();
    const auto part = std::find_if(parts.begin(), parts.end(), [&](const RendererPart& p) { return p.name == name; });
    return part == parts.end() ? nullptr : &*part;
}

std::string_view fetch_script() { return fetch_renderers_sh; }

std::filesystem::path python_in(const std::filesystem::path& renderers) {
#ifdef _WIN32
    return renderers / kPythonPart / "python.exe";
#else
    return renderers / kPythonPart / "bin/python3";
#endif
}

bool has_part(const std::filesystem::path& folder, const RendererPart& part) {
    const std::filesystem::path files = folder / part.name / kFilesList;
    if (!std::filesystem::exists(files)) return false;
    const std::vector<std::byte> bytes = read_file(files);
    return std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == part.files;
}

}  // namespace vxl
