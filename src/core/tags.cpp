#include "tags.hpp"

#include <algorithm>
#include <set>

#include "errors.hpp"
#include "scene.hpp"

namespace vxl {
namespace {

using Tags = std::set<std::string>;

constexpr const char* kKey = "_vxl_tags";
constexpr char kBetween = '\n';

std::string trimmed(const std::string& text) {
    const size_t first = text.find_first_not_of(' ');
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(' ') - first + 1);
}

Tags read_tags(const Dict& attributes) {
    Tags out;
    const auto it = attributes.find(kKey);
    if (it == attributes.end()) return out;
    const std::string& text = it->second;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = std::min(text.find(kBetween, at), text.size());
        if (std::string tag = trimmed(text.substr(at, end - at)); !tag.empty()) out.insert(std::move(tag));
        at = end + 1;
    }
    return out;
}

void write_tags(Document& doc, int node, const Tags& tags) {
    Dict& attributes = std::get<TransformNode>(doc.nodes.at(node)).attributes;
    if (tags.empty()) {
        attributes.erase(kKey);
        return;
    }
    std::string text;
    for (const std::string& t : tags) text += (text.empty() ? "" : std::string(1, kBetween)) + t;
    attributes[kKey] = text;
}

std::string checked(const std::string& tag) {
    std::string name = trimmed(tag);
    if (name.empty()) throw InvalidArgument("a tag needs a name");
    if (name.find(kBetween) != std::string::npos) throw InvalidArgument("a tag must fit on one line");
    return name;
}

}  // namespace

std::vector<std::string> tags_of(const Document& doc, int node) {
    const Tags tags = read_tags(transform_node(doc, node).attributes);
    return {tags.begin(), tags.end()};
}

std::vector<std::string> all_tags(const Document& doc) {
    Tags all;
    for (const auto& [id, node] : doc.nodes)
        if (const auto* t = std::get_if<TransformNode>(&node)) all.merge(read_tags(t->attributes));
    return {all.begin(), all.end()};
}

std::vector<int> tagged_nodes(const Document& doc, const std::string& tag) {
    std::vector<int> out;
    for (const auto& [id, node] : doc.nodes)
        if (const auto* t = std::get_if<TransformNode>(&node); t && read_tags(t->attributes).contains(tag)) out.push_back(id);
    return out;
}

Document with_tags(Document doc, std::span<const int> nodes, std::span<const std::string> tags) {
    Tags added;
    for (const std::string& t : tags) added.insert(checked(t));
    for (const int n : nodes) {
        Tags all = read_tags(transform_node(doc, n).attributes);
        all.insert(added.begin(), added.end());
        write_tags(doc, n, all);
    }
    return doc;
}
Document with_tag(Document doc, std::span<const int> nodes, const std::string& tag) { return with_tags(std::move(doc), nodes, std::span(&tag, 1)); }

Document without_tag(Document doc, std::span<const int> nodes, const std::string& tag) {
    for (const int n : nodes) {
        Tags tags = read_tags(transform_node(doc, n).attributes);
        tags.erase(tag);
        write_tags(doc, n, tags);
    }
    return doc;
}

Document with_renamed_tag(const Document& doc, const std::string& tag, const std::string& name) {
    const std::vector<int> nodes = tagged_nodes(doc, tag);
    return with_tag(without_tag(doc, nodes, tag), nodes, name);
}

}  // namespace vxl
