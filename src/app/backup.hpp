#pragma once

#include <filesystem>
#include <future>
#include <string>

#include "editor.hpp"

namespace vxl {

// Keeps a copy of unsaved work in a file, for when the program or the computer stops. There is one as long as the work is unsaved.
class Backup {
public:
    explicit Backup(std::filesystem::path file) : file_(std::move(file)) {}

    const std::filesystem::path& file() const { return file_; }
    // Left over from a run that did not end by itself. Nothing is written until it is kept or discarded.
    bool is_left_over() const { return left_over_; }
    void look_for_left_over();
    // "5 minutes ago"
    const std::string& age() const { return age_; }
    // It is open again, and still unsaved.
    void keep();
    void discard();

    // Once per frame. True when a copy is due, which `write` then makes in the background.
    bool is_due(const Editor& editor, double seconds);
    void write(const Editor& editor);

private:
    std::filesystem::path file_;
    std::string age_;
    bool left_over_ = false, written_ = false;
    bool failed_ = false;  // the last time, which was reported
    double waited_ = 0.0;
    int revision_ = -1;
    std::future<void> writing_;
};

}  // namespace vxl
