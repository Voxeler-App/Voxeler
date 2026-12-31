#include "sky_file.hpp"

#include <algorithm>
#include <utility>

#include "paths.hpp"

namespace vxl {
namespace {

std::optional<std::filesystem::path> found_from(const std::filesystem::path& scene, const std::filesystem::path& name) {
    std::error_code problem;
    const std::filesystem::path folder = std::filesystem::canonical(std::filesystem::absolute(scene).parent_path(), problem);
    if (problem) return std::nullopt;
    const std::filesystem::path file = std::filesystem::canonical(folder / name, problem);
    if (problem || extension_of(file) != ".hdr" || !std::filesystem::is_regular_file(file, problem)) return std::nullopt;
    return file;
}

}  // namespace

std::optional<std::filesystem::path> sky_file(const RenderSettings& s) {
    const std::filesystem::path file = from_utf8(s.sky_image);
    return file.is_absolute() ? std::optional(file) : std::nullopt;
}

Document with_sky_found(Document doc, const std::filesystem::path& scene) {
    std::string text = render_settings_from(doc.render_objects).sky_image;
    if (text.empty()) return doc;
    std::replace(text.begin(), text.end(), '\\', '/');
    std::filesystem::path name = from_utf8(text);
    if (name.has_root_path()) name = name.filename();
    doc.render_objects = with_sky_image(std::move(doc.render_objects), to_utf8(found_from(scene, name).value_or(name)));
    return doc;
}

Document with_sky_beside(Document doc, const std::filesystem::path& scene) {
    const auto file = sky_file(render_settings_from(doc.render_objects));
    if (!file) return doc;
    const std::filesystem::path folder = std::filesystem::weakly_canonical(std::filesystem::absolute(scene).parent_path());
    const std::filesystem::path name = std::filesystem::weakly_canonical(*file).lexically_relative(folder);
    // There is no way from one drive of Windows to another.
    const std::u8string text = (name.empty() ? file->filename() : name).generic_u8string();
    doc.render_objects = with_sky_image(std::move(doc.render_objects), {text.begin(), text.end()});
    return doc;
}

}  // namespace vxl
