#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "core/edit_ops.hpp"
#include "format/document.hpp"

namespace vxl {

// Voxels lifted off an object, so repeated moves do not eat the voxels they pass over.
struct Floating {
    ModelPtr result;
    ModelPtr background;
    Patch patch;
    Vec3i low{};  // where the result starts in the background
};

// The selected cells of the edited object, and the voxels that were moved with them.
class VoxelSelection {
public:
    // Null when nothing is selected.
    const ModelPtr& marks() const { return marks_; }
    // Keeps what floats, for steps of a move and changes of the size.
    void show(ModelPtr marks) { marks_ = std::move(marks); }
    void replace(ModelPtr marks);
    // The next move lifts the voxels off anew.
    void land() { floating_.reset(); }

    std::optional<Floating> lifted_from(const ModelPtr& model) const;
    // After a move from one model to `f.result`.
    void keep(Floating f, const ModelPtr& from, ModelPtr marks_before);
    // Goes back or forth with the model, when undo or redo do that with a move.
    void follow(const ModelPtr& before, const ModelPtr& now);

private:
    struct Move {
        std::weak_ptr<const VoxelModel> from, to;
        ModelPtr marks_from, marks_to;
    };

    ModelPtr marks_;
    std::optional<Floating> floating_;
    std::vector<Move> moves_;
};

}  // namespace vxl
