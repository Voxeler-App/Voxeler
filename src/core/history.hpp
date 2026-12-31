#pragma once

#include <deque>

#include "format/document.hpp"

namespace vxl {

// Undo stack bounded by its length and by the memory of what each step does not share with the one before.
class History {
public:
    explicit History(Document initial, size_t max_bytes = size_t{512} << 20, size_t max_steps = 1000);

    const Document& current() const { return steps_[position_]; }
    // Ignores a step that changes nothing.
    void commit(Document next);
    bool can_undo() const { return position_ > 0; }
    bool can_redo() const { return position_ + 1 < steps_.size(); }
    void undo();
    void redo();
    void mark_saved() { saved_ = static_cast<long>(position_); }
    void mark_unsaved() { saved_ = -1; }
    bool modified() const { return saved_ != static_cast<long>(position_); }

private:
    std::deque<Document> steps_;
    std::deque<size_t> costs_;
    size_t position_ = 0;
    size_t bytes_ = 0;
    size_t max_bytes_, max_steps_;
    long saved_ = 0;
};

}  // namespace vxl
