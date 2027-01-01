#include "program_run.hpp"

#include <random>

#include "core/errors.hpp"

namespace vxl {
namespace {

constexpr size_t kLastWords = 4;

}  // namespace

ProgramRun::Folder::Folder() {
    std::random_device random;
    do path_ = std::filesystem::temp_directory_path() / ("voxeler-" + std::to_string(random()) + std::to_string(random()));
    while (!std::filesystem::create_directory(path_));
    std::filesystem::permissions(path_, std::filesystem::perms::owner_all);
}

ProgramRun::Folder::~Folder() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
}

ProgramRun::ProgramRun(platform::Host& host, std::string name, const std::function<std::vector<std::string>(const std::filesystem::path&)>& prepare)
    : name_(std::move(name)), program_(host.start(prepare(folder_.path()), {})) {
    progress_.status = "Starting";
}

void ProgramRun::read_output() {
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

bool ProgramRun::update() {
    // Asked first, so that everything written before the end is read.
    const std::optional<int> code = program_->exit_code();
    read_output();
    if (!code) return false;
    if (*code == 0) return true;
    std::string words = name_ + " stopped before it was done.";
    for (const std::string& line : last_words_) words += "\n" + line;
    throw ProgramError(words);
}

}  // namespace vxl
