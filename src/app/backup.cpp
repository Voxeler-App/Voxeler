#include "backup.hpp"

#include <chrono>
#include <utility>

#include "core/errors.hpp"
#include "core/sky_file.hpp"
#include "core/vox_io.hpp"
#include "format/vxlr_io.hpp"

namespace vxl {
namespace {

constexpr double kSecondsBetween = 60.0;

std::string ago(std::chrono::minutes time) {
    const auto count = [](long long n, const char* unit) { return std::to_string(n) + " " + unit + (n == 1 ? "" : "s") + " ago"; };
    const long long minutes = time.count();
    if (minutes < 1) return "just now";
    if (minutes < 60) return count(minutes, "minute");
    if (minutes < 48 * 60) return count(minutes / 60, "hour");
    return count(minutes / (24 * 60), "day");
}

}  // namespace

void Backup::look_for_left_over() {
    left_over_ = std::filesystem::exists(file_);
    if (left_over_) age_ = ago(std::chrono::duration_cast<std::chrono::minutes>(std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(file_)));
}

void Backup::keep() {
    left_over_ = false;
    written_ = true;
}

void Backup::discard() {
    if (writing_.valid()) writing_.wait();
    // Before it can fail, so that this is tried and reported once.
    left_over_ = written_ = false;
    waited_ = 0.0;
    std::filesystem::remove(file_);
}

bool Backup::is_due(const Editor& editor, double seconds) {
    if (left_over_) return false;
    if (writing_.valid()) {
        if (writing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        try {
            writing_.get();
            failed_ = false;
        } catch (const std::exception& e) {
            revision_ = -1;
            // A full disk would interrupt the work every minute.
            if (!std::exchange(failed_, true)) throw FileError("There is no backup of your unsaved work, so save it soon. Voxeler tries again every minute.\n" + std::string(e.what()));
        }
    }
    if (!editor.modified()) {
        if (written_) discard();
        waited_ = 0.0;
        return false;
    }
    waited_ += seconds;
    return waited_ >= kSecondsBetween && !editor.stroking() && editor.revision() != revision_;
}

void Backup::write(const Editor& editor) {
    waited_ = 0.0;
    revision_ = editor.revision();
    written_ = true;
    writing_ = std::async(std::launch::async, [doc = editor.committed(), file = file_] {
        std::filesystem::create_directories(file.parent_path());
        write_file(file, write_vxlr(with_sky_beside(doc, file)));
    });
}

}  // namespace vxl
