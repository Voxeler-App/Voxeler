#pragma once

#include <array>
#include <map>
#include <string>
#include <vector>

#include "editor.hpp"

namespace vxl {

// The objects of the scene as a tree, with their tags.
class ObjectList {
public:
    explicit ObjectList(Editor& editor) : editor_(editor) {}

    // True when the view should move to the selected objects.
    bool draw();
    // The name of an object, or what it is when it has none.
    const std::string& label_of(int node);

private:
    void row(int node);
    void tag_row(int node);
    void tag_menu(int node, const std::string& tag);
    void add_tag_menu(int node, float top);
    // The selected objects when this is one of them.
    std::vector<int> meant_with(int node) const;

    Editor& editor_;
    bool view_wanted_ = false;
    std::map<int, std::string> labels_;
    int labels_revision_ = -1;
    std::array<char, 128> tag_name_{};  // being typed
};

}  // namespace vxl
