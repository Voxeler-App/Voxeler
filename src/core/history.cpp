#include "history.hpp"

#include <algorithm>

namespace vxl {
namespace {

size_t added_bytes(const Document& before, const Document& after) {
    size_t bytes = sizeof(Document);
    for (const ModelPtr& m : after.models)
        if (std::find(before.models.begin(), before.models.end(), m) == before.models.end()) bytes += m->cells().size();
    return bytes;
}

}  // namespace

History::History(Document initial, size_t max_bytes) : max_bytes_(max_bytes) {
    steps_.push_back(std::move(initial));
    costs_.push_back(0);
}

void History::commit(Document next) {
    while (steps_.size() > position_ + 1) {
        bytes_ -= costs_.back();
        steps_.pop_back();
        costs_.pop_back();
    }
    if (saved_ > static_cast<long>(position_)) saved_ = -1;
    const size_t cost = added_bytes(current(), next);
    steps_.push_back(std::move(next));
    costs_.push_back(cost);
    bytes_ += cost;
    ++position_;
    while (bytes_ > max_bytes_ && position_ > 1) {
        bytes_ -= costs_[1];
        costs_[1] = 0;
        steps_.pop_front();
        costs_.pop_front();
        --position_;
        if (saved_ >= 0) --saved_;
    }
}

void History::undo() {
    if (can_undo()) --position_;
}
void History::redo() {
    if (can_redo()) ++position_;
}

}  // namespace vxl
