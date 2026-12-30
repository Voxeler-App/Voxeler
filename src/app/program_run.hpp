#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "platform/platform.hpp"
#include "render/offline.hpp"

namespace vxl {

// Another program at work, with a private folder for what it needs. Destroying it stops the program and removes the folder.
class ProgramRun {
public:
    // `prepare` fills the folder and returns the arguments to start with. `name` is for messages.
    ProgramRun(platform::Host& host, std::string name, const std::function<std::vector<std::string>(const std::filesystem::path&)>& prepare);
    // True once it has finished well. Throws its last words when it has not.
    bool update();
    const std::filesystem::path& folder() const { return folder_.path(); }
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

    std::string name_;
    Folder folder_;
    std::unique_ptr<platform::Program> program_;
    std::string unread_;
    std::vector<std::string> last_words_;
    OfflineProgress progress_;
};

}  // namespace vxl
