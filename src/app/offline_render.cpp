#include "offline_render.hpp"

#include <random>

#include "core/errors.hpp"

namespace vxl {
namespace {

constexpr size_t kLastWords = 4;

}  // namespace

OfflineRender::Folder::Folder() {
    std::random_device random;
    do path_ = std::filesystem::temp_directory_path() / ("voxeler-" + std::to_string(random()) + std::to_string(random()));
    while (!std::filesystem::create_directory(path_));
    std::filesystem::permissions(path_, std::filesystem::perms::owner_all);
}

OfflineRender::Folder::~Folder() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
}

OfflineRender::OfflineRender(platform::Host& host, const OfflineEngine& engine, const std::filesystem::path& python, const OfflineScene& scene)
    : engine_(engine), width_(scene.shot.width), height_(scene.shot.height), program_(host.start(write_job(engine, scene, folder_.path(), python))) {
    progress_.status = "Starting";
}

void OfflineRender::read_output() {
    unread_ += program_->take_output();
    size_t from = 0;
    for (size_t end; (end = unread_.find('\n', from)) != std::string::npos; from = end + 1) {
        const std::string line = unread_.substr(from, end - from);
        if (auto news = progress_in(line)) {
            progress_ = std::move(*news);
        } else if (line.find_first_not_of(" \r\t") != std::string::npos) {
            if (last_words_.size() == kLastWords) last_words_.erase(last_words_.begin());
            last_words_.push_back(line);
        }
    }
    unread_.erase(0, from);
}

std::optional<LightImage> OfflineRender::update() {
    // Asked first, so that everything written before the end is read.
    const std::optional<int> code = program_->exit_code();
    read_output();
    if (!code) return std::nullopt;
    if (*code == 0 && std::filesystem::exists(folder_.path() / kPictureFile)) return read_light(folder_.path(), width_, height_);
    std::string words = std::string(engine_.name) + " stopped without a picture.";
    for (const std::string& line : last_words_) words += "\n" + line;
    throw ProgramError(words);
}

}  // namespace vxl
