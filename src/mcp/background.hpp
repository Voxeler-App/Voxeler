#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <future>

#include "core/stop.hpp"
#include "json.hpp"

namespace vxl::mcp {

struct Answer {
    Json facts;
    std::vector<std::byte> png = {};  // empty without a picture
};

// Makes pictures while other calls are served. Destroying it stops the work.
class Background {
public:
    struct Progress {
        StopFlag stop = false;
        std::atomic<int> done = 0;  // pictures
        std::atomic<double> share = 0.0;
    };
    // Returns what to say at the end. Throws Stopped.
    using Work = std::function<Answer(Progress&)>;

    Background(size_t pictures, Work work);
    ~Background();
    Background(const Background&) = delete;
    Background& operator=(const Background&) = delete;

    // Returns early when the work ends. True when it has.
    bool wait(std::chrono::seconds longest) const { return work_.wait_for(longest) == std::future_status::ready; }
    // What is finished by then stays.
    void stop();
    // How far it is, or what was made. Throws what went wrong.
    Answer answer() const;

private:
    using Clock = std::chrono::steady_clock;
    double seconds() const { return std::chrono::duration<double>(Clock::now() - start_).count(); }

    const size_t pictures_;
    const Clock::time_point start_ = Clock::now();
    Progress progress_;
    std::atomic<double> seconds_ = 0.0;  // that all of it took
    std::shared_future<Answer> work_;
};

}  // namespace vxl::mcp
