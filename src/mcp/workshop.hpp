#pragma once

#include <map>
#include <optional>
#include <string>

#include "app/editor.hpp"
#include "background.hpp"
#include "folders.hpp"
#include "photographer.hpp"

namespace vxl::mcp {

// A file as it was when a scene was read from it or saved to it.
struct KnownFile {
    std::filesystem::path place;
    std::filesystem::file_time_type time;
    uintmax_t bytes = 0;
    friend bool operator==(const KnownFile&, const KnownFile&) = default;
};
KnownFile known_file(const std::filesystem::path& place);

struct OpenScene {
    Editor editor;
    std::optional<KnownFile> file;
};

inline constexpr size_t kMaxScenes = 4;
inline constexpr size_t kMaxVoxelBytes = size_t{1} << 30;
// Throws when scenes would take too much memory together.
void check_room(const std::vector<const Document*>& docs, size_t max_bytes);

// The scenes that are open, each under a name of its own, and what tools need to work on them.
class Workshop {
public:
    // At most `max_bytes` of voxels, in all open scenes.
    explicit Workshop(Folders where, size_t max_bytes = kMaxVoxelBytes) : folders(std::move(where)), max_bytes_(max_bytes) {}

    // Returns its name.
    std::string add(Document doc, std::optional<KnownFile> file);
    OpenScene& scene(const std::string& name);
    void close(const std::string& name);
    // One undo step. Throws, and changes nothing, when the open scenes would become too large.
    void apply(OpenScene& scene, Document next);

    const Folders folders;
    Photographer photographer;
    std::unique_ptr<Background> background;  // the last one that was started

private:
    void check_room(const OpenScene* replaced, const Document& next) const;

    std::map<std::string, OpenScene> scenes_;
    size_t max_bytes_;
};

}  // namespace vxl::mcp
