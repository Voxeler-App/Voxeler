#pragma once

#include <span>
#include <string>
#include <vector>

#include "format/document.hpp"

// Names that objects and groups carry, any number each. A tag exists as long as something carries it.
namespace vxl {

// Sorted, each once.
std::vector<std::string> tags_of(const Document& doc, int node);
std::vector<std::string> all_tags(const Document& doc);
std::vector<int> tagged_nodes(const Document& doc, const std::string& tag);
Document with_tags(Document doc, std::span<const int> nodes, std::span<const std::string> tags);
Document with_tag(Document doc, std::span<const int> nodes, const std::string& tag);
Document without_tag(Document doc, std::span<const int> nodes, const std::string& tag);
// Joins the two when the new name is taken.
Document with_renamed_tag(const Document& doc, const std::string& tag, const std::string& name);

}  // namespace vxl
