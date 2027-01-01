#include "folders.hpp"

#include <algorithm>
#include <array>

#include "core/errors.hpp"
#include "core/paths.hpp"

namespace vxl::mcp {
namespace {

constexpr uintmax_t kLargestFile = uintmax_t{1} << 29;  // the largest object alone takes as much

// Where write_file puts the new content first.
std::filesystem::path before_rename(std::filesystem::path place) { return place += ".tmp"; }

bool is_link(const std::filesystem::path& place) {
    std::error_code error;
    return std::filesystem::is_symlink(std::filesystem::symlink_status(place, error));
}

}  // namespace

Folders::Folders(std::span<const std::filesystem::path> named) {
    if (named.empty()) throw InvalidArgument("name at least one folder");
    for (const std::filesystem::path& folder : named) {
        std::error_code error;
        const std::filesystem::path place = std::filesystem::canonical(folder, error);
        if (error || !std::filesystem::is_directory(place, error)) throw FileError("there is no folder " + to_utf8(folder));
        folders_.push_back(place);
    }
}

bool Folders::holds(const std::filesystem::path& place) const {
    return std::any_of(folders_.begin(), folders_.end(), [&](const std::filesystem::path& folder) { return std::mismatch(folder.begin(), folder.end(), place.begin(), place.end()).first == folder.end(); });
}

std::string Folders::list() const {
    std::string out;
    for (const std::filesystem::path& folder : folders_) out += (out.empty() ? "" : ", ") + to_utf8(folder);
    return out;
}

std::filesystem::path Folders::place_of(const std::string& name) const {
    // The system would stop reading the name there, and so reach another file than the one checked here.
    if (name.find('\0') != std::string::npos) throw FileError("a file name must not contain a zero byte");
    const std::filesystem::path wanted = folders_.front() / from_utf8(name), file = wanted.filename();
    if (file.empty() || file == "." || file == "..") throw FileError(name + " does not name a file");
    // One message for all, so that nothing about other folders can be learned.
    const FileError outside(name + " is not in a folder that is there and may be used. Those are, with what is in them: " + list());
    std::error_code error;
    const std::filesystem::path folder = std::filesystem::canonical(wanted.parent_path(), error);
    if (error || !holds(folder)) throw outside;
    const std::filesystem::path place = folder / file;
    if (!is_link(place)) return place;
    const std::filesystem::path target = std::filesystem::canonical(place, error);
    if (error || !holds(target)) throw outside;
    return target;
}

std::filesystem::path Folders::folder_of(const std::string& name) const {
    if (name.find('\0') != std::string::npos) throw FileError("a folder name must not contain a zero byte");
    std::error_code error;
    const std::filesystem::path place = std::filesystem::canonical(folders_.front() / from_utf8(name), error);
    if (error || !holds(place) || !std::filesystem::is_directory(place, error)) throw FileError(name + " is not a folder that is there and may be used. Those are, with what is in them: " + list());
    return place;
}

void check_readable(const std::filesystem::path& place) {
    std::error_code error;
    // Reading a pipe or a device might never end.
    if (!std::filesystem::is_regular_file(place, error)) throw FileError("there is no file " + to_utf8(place));
    if (std::filesystem::file_size(place) > kLargestFile) throw FileError(to_utf8(place) + " is larger than " + std::to_string(kLargestFile >> 20) + " MB");
}

void check_writable(std::span<const std::filesystem::path> places, bool overwrite, const std::filesystem::path& own) {
    std::string there;
    for (const std::filesystem::path& place : places)
        for (const std::filesystem::path& file : {place, before_rename(place)}) {
            if (is_link(file)) throw FileError(to_utf8(file) + " is a link");
            std::error_code error;
            if (std::filesystem::is_directory(file, error)) throw FileError(to_utf8(file) + " is a folder");
            if (file != own && std::filesystem::exists(file, error)) there += (there.empty() ? "" : ", ") + to_utf8(file);
        }
    if (!there.empty() && !overwrite) throw FileError("already there: " + there + ". Choose another name, or set \"overwrite\" when it may be replaced");
}

void check_still_writable(const Folders& folders, const std::filesystem::path& place, bool overwrite) {
    if (folders.place_of(to_utf8(place)) != place) throw FileError(to_utf8(place) + " leads to another place by now");
    check_writable(std::array{place}, overwrite);
}

void make_folder(const std::filesystem::path& place) {
    std::error_code error;
    std::filesystem::create_directory(place, error);
    if (!std::filesystem::is_directory(place, error)) throw FileError("cannot make the folder " + to_utf8(place));
}

}  // namespace vxl::mcp
