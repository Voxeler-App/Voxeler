#pragma once

#include <array>

#include "editor.hpp"
#include "object_list.hpp"
#include "shortcuts.hpp"

namespace vxl {

// Everything about the selected objects.
class PropertiesPanel {
public:
    PropertiesPanel(Editor& editor, ObjectList& objects, const Shortcuts& keys) : editor_(editor), objects_(objects), keys_(keys) {}

    void draw();

private:
    void object_controls();
    void object_size_controls();
    void voxel_controls();
    void edge_controls();
    void combine_controls();
    void align_controls();

    Editor& editor_;
    ObjectList& objects_;
    const Shortcuts& keys_;
    std::array<int, 3> repeat_{2, 1, 1};
    int reach_ = 1;  // of the edge tools
    std::array<int, 3> resize_{32, 32, 32};
    int resize_for_ = -1;
};

}  // namespace vxl
