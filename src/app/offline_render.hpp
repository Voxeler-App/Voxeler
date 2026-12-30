#pragma once

#include <optional>

#include "platform/platform.hpp"
#include "render/offline.hpp"

namespace vxl {

inline constexpr const char* kNoRenderers = "This build has only Voxeler's own renderer. The build target \"renderers\" adds the others.";

// One picture in the making by another program. Destroying it stops the program and removes its files.
class OfflineRender {
public:
    OfflineRender(platform::Host& host, const OfflineEngine& engine, const std::filesystem::path& python, const OfflineScene& scene);
    // The picture, once it is finished.
    std::optional<LightImage> update();
    const OfflineProgress& progress() const { return progress_; }

private:
    class Folder {
    public:
        Folder();
        ~Folder();
        Folder(const Folder&) = delete;
        Folder& operator=(const Folder&) = delete;
        const std::filesystem::path& path() const { return path_; }

    private:
        std::filesystem::path path_;
    };

    void read_output();

    const OfflineEngine& engine_;
    int width_, height_;
    Folder folder_;
    std::unique_ptr<platform::Program> program_;
    std::string unread_;
    std::vector<std::string> last_words_;
    OfflineProgress progress_;
};

}  // namespace vxl
