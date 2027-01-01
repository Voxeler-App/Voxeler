#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace vxl::mcp {

// The folders named at the start, which are the only places where files are read and written.
class Folders {
public:
    // All of them must be there.
    explicit Folders(std::span<const std::filesystem::path> named);

    // The true place of a file, after following every link. Names that are not absolute count from the first folder.
    // Throws a FileError when it is not inside, whether by "..", by a link or by its name.
    std::filesystem::path place_of(const std::string& name) const;
    // The same for a folder that is there, which can also be one of those named at the start.
    std::filesystem::path folder_of(const std::string& name) const;
    // For messages.
    std::string list() const;

private:
    bool holds(const std::filesystem::path& place) const;

    std::vector<std::filesystem::path> folders_;
};

// Of a file that is there.
void check_readable(const std::filesystem::path& place);
// Throws when one of the files is already there, or something would lead the writing elsewhere. With `overwrite` files may be replaced, and `own` always.
void check_writable(std::span<const std::filesystem::path> places, bool overwrite, const std::filesystem::path& own = {});
// Right before writing a place that was checked long ago.
void check_still_writable(const Folders& folders, const std::filesystem::path& place, bool overwrite);
// Unless it is there.
void make_folder(const std::filesystem::path& place);

}  // namespace vxl::mcp
