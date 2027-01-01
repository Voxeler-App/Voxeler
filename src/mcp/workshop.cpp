#include "workshop.hpp"

#include <array>
#include <cstdio>
#include <random>
#include <set>

namespace vxl::mcp {
namespace {

constexpr size_t kMaxNodes = size_t{1} << 16;  // of one scene. An object or group takes two

// At random, so that a name from an earlier run does not mean another scene.
std::string new_name() {
    std::array<char, 24> out{};
    std::snprintf(out.data(), out.size(), "scene-%08x", static_cast<unsigned>(std::random_device{}()));
    return out.data();
}

void check_nodes(const Document& doc) {
    if (doc.nodes.size() > kMaxNodes) throw InvalidArgument("the scene would have more than " + std::to_string(kMaxNodes / 2) + " objects and groups");
}

// Objects often share their voxels, also with copies of the scene.
size_t bytes_of(const std::vector<const Document*>& docs) {
    std::set<ModelPtr> models;
    for (const Document* doc : docs) models.insert(doc->models.begin(), doc->models.end());
    size_t bytes = 0;
    for (const ModelPtr& m : models) bytes += m->bytes();
    return bytes;
}

}  // namespace

KnownFile known_file(const std::filesystem::path& place) { return {place, std::filesystem::last_write_time(place), std::filesystem::file_size(place)}; }

std::string Workshop::add(Document doc, std::optional<KnownFile> file) {
    if (scenes_.size() == kMaxScenes) throw InvalidArgument(std::to_string(kMaxScenes) + " scenes are open already. Close one first");
    check_room(nullptr, doc);
    std::string name = new_name();
    while (scenes_.contains(name)) name = new_name();
    scenes_.emplace(name, OpenScene{Editor(std::move(doc)), std::move(file)});
    return name;
}

OpenScene& Workshop::scene(const std::string& name) {
    const auto it = scenes_.find(name);
    if (it == scenes_.end()) throw InvalidArgument("no scene \"" + name + "\" is open. Scenes are gone once they are closed or the server has stopped. Open the file again, or make a new scene");
    return it->second;
}

void Workshop::close(const std::string& name) {
    scene(name);
    scenes_.erase(name);
}

void Workshop::apply(OpenScene& scene, Document next) {
    check_room(&scene, next);
    scene.editor.apply(std::move(next));
}

void check_room(const std::vector<const Document*>& docs, size_t max_bytes) {
    for (const Document* doc : docs) check_nodes(*doc);
    if (bytes_of(docs) > max_bytes) throw InvalidArgument("the scenes together would take more than " + std::to_string(max_bytes >> 20) + " MB of voxels");
}

void Workshop::check_room(const OpenScene* replaced, const Document& next) const {
    std::vector<const Document*> docs{&next};
    for (const auto& [name, scene] : scenes_)
        if (&scene != replaced) docs.push_back(&scene.editor.document());
    mcp::check_room(docs, max_bytes_);
}

}  // namespace vxl::mcp
