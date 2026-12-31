#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <vector>

#include "renderer_download.hpp"

namespace vxl {

// The other renderers on this computer, and the download of one more.
class RendererStore {
public:
    struct Files {
        std::optional<std::filesystem::path> folder;  // the one that has everything the renderer needs
        std::vector<RendererPart> missing;            // in the user's own folder
    };

    explicit RendererStore(platform::Host& host) : host_(host) {}

    // Remembered until a download or removal ends, or look_again.
    const Files& files_of(const OfflineEngine& engine);
    void look_again() { files_.clear(); }
    // Others came with the app.
    bool can_remove(const OfflineEngine& engine) { return files_of(engine).folder == own_folder(); }
    void remove(const OfflineEngine& engine);

    const std::optional<RendererDownload>& download() const { return download_; }
    void start_download(const OfflineEngine& engine);
    void update_download();
    void stop_download();

private:
    std::filesystem::path own_folder() const { return host_.renderer_folders().front(); }

    platform::Host& host_;
    std::map<const OfflineEngine*, Files> files_;
    std::optional<RendererDownload> download_;
};

}  // namespace vxl
