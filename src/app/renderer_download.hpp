#pragma once

#include <memory>
#include <vector>

#ifdef _WIN32
#include "windows_fetch.hpp"
#else
#include "program_run.hpp"
#endif
#include "render/renderer_parts.hpp"

namespace vxl {

// Puts parts of the other renderers into a folder, one after the other. Destroying it stops the download and leaves
// only finished parts.
class RendererDownload {
public:
    RendererDownload(platform::Host& host, std::string name, std::filesystem::path folder, std::vector<RendererPart> parts);
    ~RendererDownload();
    RendererDownload(const RendererDownload&) = delete;
    RendererDownload& operator=(const RendererDownload&) = delete;

    bool update();  // true once everything is there
    OfflineProgress progress() const;
    const std::string& name() const { return name_; }

private:
    void start();
    uint64_t bytes_of_first(size_t count) const;

    platform::Host& host_;
    std::string name_;
    std::filesystem::path folder_;
    std::vector<RendererPart> parts_;
    size_t current_ = 0;
#ifdef _WIN32
    std::unique_ptr<WindowsFetch> run_;
#else
    std::unique_ptr<ProgramRun> run_;
#endif
};

}  // namespace vxl
