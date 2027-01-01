#include "background.hpp"

#include <cmath>

namespace vxl::mcp {

Background::Background(size_t pictures, Work work) : pictures_(pictures) {
    work_ = std::async(std::launch::async, [this, make = std::move(work)] {
        Answer made = make(progress_);
        seconds_ = seconds();
        return made;
    });
}

Background::~Background() { stop(); }

void Background::stop() {
    progress_.stop = true;
    work_.wait();
}

Answer Background::answer() const {
    const bool ended = wait(std::chrono::seconds(0));
    const auto rounded = [](double seconds) { return static_cast<int>(std::lround(seconds)); };
    Answer out{Json::Members{{"pictures", pictures_}, {"done", progress_.done.load()}, {"state", ended ? "finished" : "working"}}};
    if (!ended) {
        if (const double share = progress_.share; share > 0.0) out.facts.set("seconds_left", rounded(seconds() * (1.0 - share) / share));
        return out;
    }
    try {
        const Answer& made = work_.get();
        for (const auto& [name, fact] : made.facts.members()) out.facts.set(name, fact);
        out.facts.set("seconds", rounded(seconds_));
        out.png = made.png;
    } catch (const Stopped&) {
        out.facts.set("state", "stopped");
    }
    return out;
}

}  // namespace vxl::mcp
