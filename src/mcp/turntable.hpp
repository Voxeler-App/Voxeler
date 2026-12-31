#pragma once

#include <chrono>
#include <future>

#include "folders.hpp"
#include "json.hpp"
#include "photographer.hpp"

namespace vxl::mcp {

struct TurntableOrder {
    std::filesystem::path place;  // an .mp4 or .gif file, or a folder for numbered .png files
    Shot first;                   // the others are turned further, once around
    std::vector<int> frames;      // of the animation, one for each picture
    bool overwrite = false;
};

// Makes pictures from all around a scene in the background, so that other calls are served meanwhile. Destroying it stops the work.
class Turntable {
public:
    // Refuses what cannot be written, before any work.
    Turntable(const Folders& folders, Document doc, TurntableOrder order);
    ~Turntable();
    Turntable(const Turntable&) = delete;
    Turntable& operator=(const Turntable&) = delete;

    // Returns early when the work ends. True when it has.
    bool wait(std::chrono::seconds longest) const { return work_.wait_for(longest) == std::future_status::ready; }
    // Finished pictures stay. An unfinished video leaves no file.
    void stop();
    // How far it is, or what was made. Throws what went wrong.
    Json facts() const;

private:
    void make_pictures(const Document& doc);
    void make_video(const Document& doc);
    void go_around(const Document& doc, const std::function<void(std::span<const std::byte>)>& use);
    // Again before each file, as the work can take long.
    void check_place(const std::filesystem::path& file) const;

    using Clock = std::chrono::steady_clock;

    const Folders folders_;
    const TurntableOrder order_;
    const Clock::time_point start_ = Clock::now();
    StopFlag stop_ = false;
    std::atomic<int> done_ = 0;  // pictures
    std::atomic<double> share_ = 0.0;
    std::atomic<double> seconds_ = 0.0;  // that all of it took
    std::shared_future<void> work_;
};

}  // namespace vxl::mcp
