#include "history.hpp"

#include <algorithm>

namespace vxl {
namespace {

constexpr size_t kMapEntry = 4 * sizeof(void*);  // links and color of the tree

size_t bytes_of(const Dict& d) {
    size_t bytes = 0;
    for (const auto& [key, value] : d) bytes += kMapEntry + sizeof(Dict::value_type) + key.size() + value.size();
    return bytes;
}
size_t bytes_of(const TransformKey& k) { return sizeof(TransformKey) + bytes_of(k.extra); }
size_t bytes_of(const ModelKey& k) { return sizeof(ModelKey) + bytes_of(k.extra); }
size_t bytes_of(const CameraSlot& c) { return sizeof(CameraSlot) + bytes_of(c.attributes); }
size_t bytes_of(int) { return sizeof(int); }

template <typename T>
size_t sum_of(const std::vector<T>& parts) {
    size_t bytes = 0;
    for (const T& p : parts) bytes += bytes_of(p);
    return bytes;
}

size_t bytes_of(const TransformNode& n) { return bytes_of(n.attributes) + sum_of(n.keys); }
size_t bytes_of(const GroupNode& n) { return bytes_of(n.attributes) + sum_of(n.children); }
size_t bytes_of(const ShapeNode& n) { return bytes_of(n.attributes) + sum_of(n.keys); }

// About what every step has its own copy of.
size_t bytes_of(const Document& doc) {
    size_t bytes = sizeof(Document) + doc.models.size() * sizeof(ModelPtr) + sum_of(doc.render_objects) + sum_of(doc.cameras);
    for (const auto& [id, node] : doc.nodes) bytes += kMapEntry + sizeof(std::pair<const int, SceneNode>) + std::visit([](const auto& n) { return bytes_of(n); }, node);
    return bytes;
}

size_t added_bytes(const Document& before, const Document& after) {
    size_t bytes = bytes_of(after) + (before.materials == after.materials ? 0 : sizeof(Materials));
    for (size_t i = 0; i < after.models.size(); ++i) {
        const ModelPtr& m = after.models[i];
        // Nearly always in the same place.
        const bool shared = (i < before.models.size() && before.models[i] == m) || std::find(before.models.begin(), before.models.end(), m) != before.models.end();
        if (!shared) bytes += i < before.models.size() ? m->bytes_beside(*before.models[i]) : m->bytes();
    }
    return bytes;
}

}  // namespace

History::History(Document initial, size_t max_bytes, size_t max_steps) : max_bytes_(max_bytes), max_steps_(max_steps) {
    steps_.push_back(std::move(initial));
    costs_.push_back(0);
}

void History::commit(Document next) {
    if (same_content(next, current())) return;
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
    while ((bytes_ > max_bytes_ || steps_.size() > max_steps_) && position_ > 1) {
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
