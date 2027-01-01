#include "renderer_download.hpp"

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/vox_io.hpp"

namespace vxl {
namespace {

// Room for the download, what comes out of it, and some to spare.
constexpr uint64_t kSpacePerByte = 5;

}  // namespace

RendererDownload::RendererDownload(platform::Host& host, std::string name, std::filesystem::path folder, std::vector<RendererPart> parts)
    : host_(host), name_(std::move(name)), folder_(std::move(folder)), parts_(std::move(parts)) {
    std::filesystem::create_directories(folder_);
    const uint64_t needed = bytes_of_first(parts_.size()) * kSpacePerByte;
    if (std::filesystem::space(folder_).available < needed) throw FileError("The disk is too full. " + name_ + " needs " + std::to_string(needed / 1000000) + " MB of free space while it is installed.");
    start();
}

RendererDownload::~RendererDownload() {
    run_.reset();
    std::error_code ignored;
    if (current_ < parts_.size()) std::filesystem::remove_all(folder_ / (parts_[current_].name + ".part"), ignored);
}

void RendererDownload::start() {
#ifdef _WIN32
    run_ = std::make_unique<WindowsFetch>([&host = host_](const std::vector<std::string>& arguments, const std::filesystem::path& folder) { return host.start(arguments, folder); }, parts_[current_], folder_);
#else
    const std::string part = parts_[current_].name;
    run_ = std::make_unique<ProgramRun>(host_, "The download of " + name_, [&](const std::filesystem::path& job) {
        write_text(job / "fetch_renderers.sh", fetch_script());
        write_text(job / "renderers.txt", renderer_list());
        return std::vector<std::string>{"/bin/sh", to_utf8(job / "fetch_renderers.sh"), to_utf8(job / "renderers.txt"), part, to_utf8(folder_ / part)};
    });
#endif
}

bool RendererDownload::update() {
    if (!run_->update()) return false;
    if (!has_part(folder_, parts_[current_])) throw ProgramError("The download of " + name_ + " is not complete.");
    if (++current_ == parts_.size()) return true;
    start();
    return false;
}

OfflineProgress RendererDownload::progress() const {
    if (current_ == parts_.size()) return {1.0f, {}};
    const OfflineProgress now = run_->progress();
    const float part = now.status == "Unpacking" ? 1.0f : now.done;
    const auto before = static_cast<float>(bytes_of_first(current_)), all = static_cast<float>(bytes_of_first(parts_.size()));
    return {(before + part * static_cast<float>(parts_[current_].bytes)) / all, now.status};
}

uint64_t RendererDownload::bytes_of_first(size_t count) const {
    uint64_t sum = 0;
    for (size_t i = 0; i < count; ++i) sum += parts_[i].bytes;
    return sum;
}

}  // namespace vxl
