#include "voxel_selection.hpp"

#include <utility>

namespace vxl {

void VoxelSelection::replace(ModelPtr marks) {
    marks_ = std::move(marks);
    land();
}

std::optional<Floating> VoxelSelection::lifted_from(const ModelPtr& model) const {
    if (floating_ && floating_->result == model) return floating_;
    auto patch = lifted(*model, *marks_);
    if (!patch) return std::nullopt;
    return Floating{model, std::make_shared<VoxelModel>(without_marked(*model, *marks_)), std::move(*patch)};
}

void VoxelSelection::keep(Floating f, const ModelPtr& from, ModelPtr marks_before) {
    floating_ = std::move(f);
    std::erase_if(moves_, [](const Move& m) { return m.from.expired() || m.to.expired(); });
    if (floating_->result != from) moves_.push_back({from, floating_->result, std::move(marks_before), marks_});
}

void VoxelSelection::follow(const ModelPtr& before, const ModelPtr& now) {
    for (const Move& m : moves_) {
        if (m.to.lock() == before && m.from.lock() == now) marks_ = m.marks_from;
        if (m.from.lock() == before && m.to.lock() == now) marks_ = m.marks_to;
    }
}

}  // namespace vxl
