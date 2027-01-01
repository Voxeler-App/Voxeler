#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "core/stop.hpp"
#include "platform/platform.hpp"
#include "render/offline.hpp"
#include "render/renderer_parts.hpp"

namespace vxl {

// Does on Windows, which has no shell, what tools/fetch_renderers.sh does on the other systems. "python" comes first, the
// others need it beside them. Destroying it stops the work and leaves only a finished part.
class WindowsFetch {
public:
    using Start = std::function<std::unique_ptr<platform::Program>(const std::vector<std::string>& arguments, const std::filesystem::path& folder)>;

    // `start` runs on another thread.
    WindowsFetch(Start start, RendererPart part, std::filesystem::path folder);
    ~WindowsFetch();
    WindowsFetch(const WindowsFetch&) = delete;
    WindowsFetch& operator=(const WindowsFetch&) = delete;

    // True once the part is there. Throws what went wrong.
    bool update();
    OfflineProgress progress() const;

private:
    void fetch();
    void download(const RendererFile& file, uint64_t before);
    void unpack();
    // Runs in the work folder, with names from there: curl and tar lose letters that are not in the code page of the system.
    // Returns what the program said. Throws ProgramError with `complaint` when it fails.
    std::string run(const std::vector<std::string>& arguments, const std::string& complaint, const std::function<void()>& meanwhile = {});
    void move_folder(const std::filesystem::path& from, const std::filesystem::path& to);

    const Start start_;
    const RendererPart part_;
    const std::filesystem::path folder_, work_folder_, files_, made_;
    StopFlag stop_ = false;
    std::atomic<uint64_t> got_ = 0;
    std::atomic<bool> unpacking_ = false;
    std::future<void> work_;
};

}  // namespace vxl
