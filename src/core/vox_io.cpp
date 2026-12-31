#include "vox_io.hpp"

#include "paths.hpp"
#include "scene.hpp"
#include "tags.hpp"
#include "tiles.hpp"

#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <bit>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace vxl {
namespace {

constexpr size_t kMaxTotalBytes = size_t{1} << 31;
// Small enough that adding a few never overflows.
constexpr int kMaxNodeId = 1 << 24;

int parse_int(std::string_view text, std::string_view what, int low, int high) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        throw VoxFormatError("bad integer for " + std::string(what) + ": '" + std::string(text) + "'");
    if (value < low || value > high) throw VoxFormatError(std::string(what) + " out of range: " + std::to_string(value));
    return value;
}

class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) : bytes_(bytes) {}

    bool done() const { return pos_ == bytes_.size(); }
    std::span<const std::byte> take(int64_t count, std::string_view what) {
        if (count < 0 || static_cast<uint64_t>(count) > bytes_.size() - pos_)
            throw VoxFormatError("truncated " + std::string(what) + " at byte " + std::to_string(pos_) + ": need " +
                                 std::to_string(count) + ", have " + std::to_string(bytes_.size() - pos_));
        const auto part = bytes_.subspan(pos_, static_cast<size_t>(count));
        pos_ += static_cast<size_t>(count);
        return part;
    }
    int32_t i32(std::string_view what) {
        const auto b = take(4, what);
        uint32_t v = 0;
        for (size_t i = 0; i < 4; ++i) v |= std::to_integer<uint32_t>(b[i]) << (8 * i);
        return static_cast<int32_t>(v);
    }
    std::string text(int64_t count, std::string_view what) {
        const auto b = take(count, what);
        std::string s(b.size(), '\0');
        std::memcpy(s.data(), b.data(), b.size());
        return s;
    }
    std::string string(std::string_view what) { return text(i32(what), what); }
    // Element count checked against the bytes left, so a corrupt count cannot trigger a huge allocation.
    int32_t count(int64_t min_element_bytes, std::string_view what) {
        const int32_t n = i32(what);
        if (n < 0 || n * min_element_bytes > static_cast<int64_t>(bytes_.size() - pos_))
            throw VoxFormatError("bad count for " + std::string(what) + ": " + std::to_string(n));
        return n;
    }
    Dict dict(std::string_view what) {
        Dict d;
        const int32_t n = count(8, what);
        for (int32_t i = 0; i < n; ++i) {
            std::string key = string(what);
            d[std::move(key)] = string(what);
        }
        return d;
    }

private:
    std::span<const std::byte> bytes_;
    size_t pos_ = 0;
};

class Writer {
public:
    void i32(int32_t value) {
        const auto v = static_cast<uint32_t>(value);
        for (int i = 0; i < 4; ++i) out_.push_back(static_cast<std::byte>(v >> (8 * i)));
    }
    void raw(std::span<const std::byte> b) { out_.insert(out_.end(), b.begin(), b.end()); }
    void bytes(std::array<uint8_t, 4> b) { raw(std::as_bytes(std::span(b))); }
    void text(std::string_view s) { raw(std::as_bytes(std::span(s.data(), s.size()))); }
    void string(std::string_view s) {
        i32(size_of(s.size()));
        text(s);
    }
    void dict(const Dict& d) {
        i32(size_of(d.size()));
        for (const auto& [k, v] : d) {
            string(k);
            string(v);
        }
    }
    // The size is filled in after the content is written.
    template <typename Fill>
    void chunk(std::string_view id, const Fill& fill) {
        text(id);
        const size_t at = out_.size();
        i32(0);
        i32(0);
        fill();
        set_i32(at, size_of(out_.size() - at - 8));
    }
    // Like a chunk, for one that only holds others.
    template <typename Fill>
    void parent_chunk(std::string_view id, const Fill& fill) {
        text(id);
        i32(0);
        const size_t at = out_.size();
        i32(0);
        fill();
        set_i32(at, size_of(out_.size() - at - 4));
    }
    size_t position() const { return out_.size(); }
    void set_i32(size_t at, int32_t value) {
        for (size_t i = 0; i < 4; ++i) out_[at + i] = static_cast<std::byte>(static_cast<uint32_t>(value) >> (8 * i));
    }
    static int32_t size_of(size_t n) {
        if (n > static_cast<size_t>(std::numeric_limits<int32_t>::max())) throw VoxFormatError("the scene is too large for a .vox file");
        return static_cast<int32_t>(n);
    }
    std::vector<std::byte> take() && { return std::move(out_); }

private:
    std::vector<std::byte> out_;
};

struct Chunk {
    std::string id;
    std::span<const std::byte> content;
    std::span<const std::byte> children;
};

Chunk next_chunk(Reader& r) {
    Chunk c;
    c.id = r.text(4, "chunk id");
    const int32_t content = r.i32("chunk size");
    const int32_t children = r.i32("chunk children size");
    c.content = r.take(content, "chunk " + c.id);
    c.children = r.take(children, "children of " + c.id);
    return c;
}

std::string take_attribute(Dict& d, const std::string& key) {
    const auto it = d.find(key);
    if (it == d.end()) return {};
    std::string value = std::move(it->second);
    d.erase(it);
    return value;
}

Vec3i parse_translation(const std::string& s) {
    std::istringstream in(s);
    std::string part;
    Vec3i t;
    for (int a = 0; a < 3; ++a) {
        if (!(in >> part)) throw VoxFormatError("bad translation '" + s + "'");
        t[a] = parse_int(part, "translation", -kMaxPosition, kMaxPosition);
    }
    return t;
}

int take_frame(Dict& d) {
    const std::string f = take_attribute(d, "_f");
    return f.empty() ? 0 : parse_int(f, "frame", 0, kMaxFrame);
}

template <typename Key>
void sort_by_frame(std::vector<Key>& keys) {
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.frame < b.frame; });
}

TransformKey parse_transform_key(Dict d) {
    TransformKey key;
    if (const std::string r = take_attribute(d, "_r"); !r.empty()) key.transform.rotation = decode_rotation(static_cast<uint8_t>(parse_int(r, "rotation", 0, 127)));
    if (const std::string t = take_attribute(d, "_t"); !t.empty()) key.transform.translation = parse_translation(t);
    key.frame = take_frame(d);
    key.extra = std::move(d);
    return key;
}

Dict transform_key_dict(const TransformKey& key) {
    Dict d = key.extra;
    if (key.transform.rotation != Rotation{}) d["_r"] = std::to_string(encode_rotation(key.transform.rotation));
    const Vec3i t = key.transform.translation;
    if (t != Vec3i{}) d["_t"] = std::to_string(t.x) + " " + std::to_string(t.y) + " " + std::to_string(t.z);
    if (key.frame != 0) d["_f"] = std::to_string(key.frame);
    return d;
}

ModelPtr parse_voxels(Vec3i size, Reader r) {
    auto model = std::make_shared<VoxelModel>(size);
    CellWriter write(*model);
    const int32_t n = r.count(4, "voxels");
    const auto data = r.take(int64_t{n} * 4, "voxels");
    for (size_t i = 0; i < data.size(); i += 4) {
        const Vec3i p{std::to_integer<int>(data[i]), std::to_integer<int>(data[i + 1]), std::to_integer<int>(data[i + 2])};
        if (!model->contains(p))
            throw VoxFormatError("voxel outside model: " + std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z));
        write.set(p, std::to_integer<uint8_t>(data[i + 3]));
    }
    return model;
}

void insert_node(Document& doc, int id, SceneNode node) {
    if (id < 0 || id > kMaxNodeId) throw VoxFormatError("node id out of range: " + std::to_string(id));
    if (!doc.nodes.emplace(id, std::move(node)).second) throw VoxFormatError("duplicate node id " + std::to_string(id));
}

// Files put each object on one of a few layers, which have a name and can be hidden.
struct Layers {
    std::map<int, Dict> attributes;
    std::map<int, int> by_node;
};

void read_node(Document& doc, Layers& layers, const Chunk& c) {
    Reader r(c.content);
    const int id = r.i32("node id");
    Dict attributes = r.dict("node attributes");
    if (c.id == "nTRN") {
        TransformNode n;
        n.attributes = std::move(attributes);
        n.child = r.i32("child id");
        r.i32("reserved");
        layers.by_node[id] = r.i32("layer id");
        const int32_t frames = r.count(4, "frames");
        if (frames < 1) throw VoxFormatError("transform node without frames: " + std::to_string(id));
        n.keys.clear();
        for (int32_t i = 0; i < frames; ++i) n.keys.push_back(parse_transform_key(r.dict("frame")));
        sort_by_frame(n.keys);
        insert_node(doc, id, std::move(n));
    } else if (c.id == "nGRP") {
        GroupNode n;
        n.attributes = std::move(attributes);
        const int32_t children = r.count(4, "children");
        for (int32_t i = 0; i < children; ++i) n.children.push_back(r.i32("child id"));
        insert_node(doc, id, std::move(n));
    } else {
        ShapeNode n;
        n.attributes = std::move(attributes);
        const int32_t models = r.count(8, "shape models");
        if (models < 1) throw VoxFormatError("shape node without models: " + std::to_string(id));
        for (int32_t i = 0; i < models; ++i) {
            ModelKey key;
            key.model = r.i32("model id");
            key.extra = r.dict("model attributes");
            key.frame = take_frame(key.extra);
            n.keys.push_back(std::move(key));
        }
        sort_by_frame(n.keys);
        insert_node(doc, id, std::move(n));
    }
}

void validate_node(const Document& doc, int id, int depth, std::set<int>& seen) {
    // Tiles add two to large objects.
    if (depth > kMaxDepth + 2) throw VoxFormatError("scene graph too deep");
    const auto it = doc.nodes.find(id);
    if (it == doc.nodes.end()) throw VoxFormatError("missing scene node " + std::to_string(id));
    if (!seen.insert(id).second) throw VoxFormatError("scene node used twice: " + std::to_string(id));
    if (const auto* t = std::get_if<TransformNode>(&it->second)) {
        const auto child = doc.nodes.find(t->child);
        if (child != doc.nodes.end() && std::holds_alternative<TransformNode>(child->second))
            throw VoxFormatError("transform node cannot hold a transform: " + std::to_string(id));
        validate_node(doc, t->child, depth + 1, seen);
    } else if (const auto* g = std::get_if<GroupNode>(&it->second)) {
        for (const int child : g->children) {
            const auto found = doc.nodes.find(child);
            if (found != doc.nodes.end() && !std::holds_alternative<TransformNode>(found->second))
                throw VoxFormatError("group child must be a transform: " + std::to_string(child));
            validate_node(doc, child, depth + 1, seen);
        }
    } else {
        for (const ModelKey& key : std::get<ShapeNode>(it->second).keys)
            if (key.model < 0 || static_cast<size_t>(key.model) >= doc.models.size())
                throw VoxFormatError("shape uses missing model " + std::to_string(key.model));
    }
}

void keep_reached_nodes(Document& doc) {
    std::set<int> seen;
    validate_node(doc, kRootNode, 0, seen);
    std::erase_if(doc.nodes, [&](const auto& entry) { return !seen.contains(entry.first); });
}

std::string layer_tag(int id, const Dict& attributes) {
    const auto it = attributes.find("_name");
    std::string name = it == attributes.end() ? "" : it->second;
    std::replace_if(name.begin(), name.end(), [](unsigned char c) { return c < ' '; }, ' ');
    return name.find_first_not_of(' ') == std::string::npos ? "Layer " + std::to_string(id) : name;
}

// What a layer hid is hidden itself. Names only matter when there are several to tell apart.
void turn_layers_into_tags(Document& doc, const Layers& layers) {
    std::map<int, std::vector<int>> used;
    for (const auto& [node, layer] : layers.by_node)
        if (node != kRootNode && doc.nodes.contains(node) && layers.attributes.contains(layer)) used[layer].push_back(node);
    for (const auto& [layer, nodes] : used) {
        const Dict& attributes = layers.attributes.at(layer);
        if (is_hidden(attributes))
            for (const int n : nodes) std::get<TransformNode>(doc.nodes.at(n)).attributes["_hidden"] = "1";
        if (used.size() > 1) doc = with_tag(std::move(doc), nodes, layer_tag(layer, attributes));
    }
}

void give_root_a_group(Document& doc) {
    auto* root = std::get_if<TransformNode>(&doc.nodes.at(kRootNode));
    if (!root) throw VoxFormatError("the scene does not start with a transform node");
    if (std::holds_alternative<GroupNode>(doc.nodes.at(root->child))) return;
    const int group = doc.nodes.rbegin()->first + 1;
    TransformNode object;
    object.child = std::exchange(root->child, group);
    doc.nodes[group] = GroupNode{{}, {group + 1}};
    doc.nodes[group + 1] = object;
}

// Files from before the scene graph existed only list models. Lay them out along x.
void build_default_scene(Document& doc) {
    TransformNode root;
    root.child = 1;
    GroupNode group;
    int next = 2;
    int x = 0;
    for (size_t i = 0; i < doc.models.size(); ++i) {
        const Vec3i size = doc.models[i]->size();
        TransformNode t;
        t.child = next + 1;
        t.keys[0].transform.translation = {x + (i == 0 ? 0 : size.x / 2), 0, size.z / 2};
        x += (i == 0 ? size.x - size.x / 2 : size.x) + 1;
        group.children.push_back(next);
        doc.nodes[next] = t;
        doc.nodes[next + 1] = ShapeNode{{}, {ModelKey{0, static_cast<int>(i), {}}}};
        next += 2;
    }
    doc.nodes[0] = root;
    doc.nodes[1] = group;
}

}  // namespace

uint8_t encode_rotation(const Rotation& r) {
    const auto column = [](Vec3i row) { return row.x != 0 ? 0 : (row.y != 0 ? 1 : 2); };
    const auto negative = [](Vec3i row) { return row.x + row.y + row.z < 0 ? 1 : 0; };
    return static_cast<uint8_t>(column(r.rows[0]) | column(r.rows[1]) << 2 | negative(r.rows[0]) << 4 |
                                negative(r.rows[1]) << 5 | negative(r.rows[2]) << 6);
}

Rotation decode_rotation(uint8_t bits) {
    const int c0 = bits & 3;
    const int c1 = (bits >> 2) & 3;
    if (c0 == 3 || c1 == 3 || c0 == c1) throw VoxFormatError("invalid rotation byte " + std::to_string(bits));
    const std::array<int, 3> columns{c0, c1, 3 - c0 - c1};
    Rotation r;
    for (size_t i = 0; i < 3; ++i) r.rows[i] = unit_axis(columns[i]) * ((bits >> (4 + i)) & 1 ? -1 : 1);
    return r;
}

Document read_vox(std::span<const std::byte> bytes) {
    Reader file(bytes);
    if (bytes.size() < 8 || file.text(4, "magic") != "VOX ") throw VoxFormatError("not a .vox file");
    Document doc;
    doc.version = file.i32("version");
    const Chunk main = next_chunk(file);
    if (main.id != "MAIN") throw VoxFormatError("expected MAIN chunk, found '" + main.id + "'");

    std::vector<Vec3i> sizes;
    size_t total_bytes = 0;
    bool has_palette = false;
    std::vector<RawChunk> unknown;
    Materials materials{};
    Layers layers;
    Reader r(main.children);
    while (!r.done()) {
        const Chunk c = next_chunk(r);
        Reader content(c.content);
        if (c.id == "SIZE") {
            Vec3i size;
            for (int a = 0; a < 3; ++a) {
                size[a] = content.i32("model size");
                if (size[a] < 1 || size[a] > kMaxTileSize) throw VoxFormatError("model size out of range: " + std::to_string(size[a]));
            }
            sizes.push_back(size);
        } else if (c.id == "XYZI") {
            if (doc.models.size() >= sizes.size()) throw VoxFormatError("XYZI chunk without SIZE");
            doc.models.push_back(parse_voxels(sizes[doc.models.size()], content));
            total_bytes += doc.models.back()->bytes();
            if (total_bytes > kMaxTotalBytes) throw VoxFormatError("the models need too much memory");
        } else if (c.id == "RGBA") {
            const auto data = content.take(1024, "palette");
            for (size_t i = 0; i < 256; ++i) {
                const auto channel = [&](size_t k) { return std::to_integer<uint8_t>(data[i * 4 + k]); };
                doc.palette[(i + 1) % 256] = {channel(0), channel(1), channel(2), channel(3)};
            }
            has_palette = true;
        } else if (c.id == "nTRN" || c.id == "nGRP" || c.id == "nSHP") {
            read_node(doc, layers, c);
        } else if (c.id == "MATL") {
            const int id = content.i32("material id");
            if (id < 0 || id > 256) throw VoxFormatError("material id out of range: " + std::to_string(id));
            materials[static_cast<size_t>(id % 256)] = content.dict("material");
        } else if (c.id == "LAYR") {
            const int id = content.i32("layer id");
            layers.attributes.emplace(id, content.dict("layer"));
        } else if (c.id == "rOBJ") {
            doc.render_objects.push_back(content.dict("render object"));
        } else if (c.id == "rCAM") {
            CameraSlot camera;
            camera.id = content.i32("camera id");
            camera.attributes = content.dict("camera");
            doc.cameras.push_back(std::move(camera));
        } else if (c.id != "PACK") {
            unknown.push_back({c.id, {c.content.begin(), c.content.end()}, {c.children.begin(), c.children.end()}});
        }
    }
    if (doc.models.size() != sizes.size()) throw VoxFormatError("SIZE chunk without XYZI");
    if (doc.models.empty()) throw VoxFormatError("file has no models");
    if (!has_palette) doc.palette = vox_fallback_palette();
    if (doc.nodes.empty()) build_default_scene(doc);
    keep_reached_nodes(doc);
    turn_layers_into_tags(doc, layers);
    give_root_a_group(doc);
    doc.materials = std::make_shared<Materials>(std::move(materials));
    doc.extra_chunks = std::make_shared<std::vector<RawChunk>>(std::move(unknown));
    doc = without_tiles(doc);
    if (const auto problem = beyond_limits(doc)) throw VoxFormatError(*problem);
    return doc;
}

namespace {

void write_model(Writer& w, const VoxelModel& model) {
    w.chunk("SIZE", [&] {
        for (int a = 0; a < 3; ++a) w.i32(model.size()[a]);
    });
    w.chunk("XYZI", [&] {
        const size_t count = w.position();
        w.i32(0);
        for_each_voxel(model, [&](Vec3i p, uint8_t c) { w.bytes({static_cast<uint8_t>(p.x), static_cast<uint8_t>(p.y), static_cast<uint8_t>(p.z), c}); });
        w.set_i32(count, Writer::size_of((w.position() - count) / 4 - 1));
    });
}

void write_node(Writer& w, int id, const TransformNode& t) {
    w.chunk("nTRN", [&] {
        w.i32(id);
        w.dict(t.attributes);
        w.i32(t.child);
        w.i32(-1);
        w.i32(id == kRootNode ? -1 : 0);  // layer
        w.i32(Writer::size_of(t.keys.size()));
        for (const TransformKey& k : t.keys) w.dict(transform_key_dict(k));
    });
}

void write_node(Writer& w, int id, const GroupNode& g) {
    w.chunk("nGRP", [&] {
        w.i32(id);
        w.dict(g.attributes);
        w.i32(Writer::size_of(g.children.size()));
        for (const int c : g.children) w.i32(c);
    });
}

void write_node(Writer& w, int id, const ShapeNode& s) {
    w.chunk("nSHP", [&] {
        w.i32(id);
        w.dict(s.attributes);
        w.i32(Writer::size_of(s.keys.size()));
        for (const ModelKey& k : s.keys) {
            w.i32(k.model);
            Dict d = k.extra;
            if (k.frame != 0) d["_f"] = std::to_string(k.frame);
            w.dict(d);
        }
    });
}

// Nodes keep their numbers, unless the reader would refuse one.
Document with_low_ids(Document doc) {
    if (next_node_id(doc) - 1 <= kMaxNodeId) return doc;
    std::map<int, int> numbers;
    for (const auto& [id, node] : doc.nodes) numbers.emplace(id, static_cast<int>(numbers.size()));
    std::map<int, SceneNode> nodes;
    for (auto& [id, node] : doc.nodes) {
        if (auto* t = std::get_if<TransformNode>(&node)) t->child = numbers.at(t->child);
        if (auto* g = std::get_if<GroupNode>(&node))
            for (int& c : g->children) c = numbers.at(c);
        nodes.emplace(numbers.at(id), std::move(node));
    }
    doc.nodes = std::move(nodes);
    return doc;
}

}  // namespace

std::vector<std::byte> write_vox(const Document& whole) {
    const Document doc = with_low_ids(with_tiles(whole));
    size_t bytes = 0;
    for (const ModelPtr& m : doc.models) bytes += m->bytes();
    if (bytes > kMaxTotalBytes) throw VoxFormatError("the scene is too large for a .vox file");
    Writer w;
    w.text("VOX ");
    w.i32(doc.version);
    w.parent_chunk("MAIN", [&] {
        for (const ModelPtr& m : doc.models) write_model(w, *m);
        for (const auto& [id, node] : doc.nodes) std::visit([&](const auto& n) { write_node(w, id, n); }, node);
        w.chunk("RGBA", [&] {
            for (size_t i = 1; i <= 256; ++i) w.bytes(std::bit_cast<std::array<uint8_t, 4>>(doc.palette[i % 256]));
        });
        for (size_t i = 1; i <= 256; ++i)
            if (const Dict& m = (*doc.materials)[i % 256]; !m.empty())
                w.chunk("MATL", [&] {
                    w.i32(static_cast<int32_t>(i));
                    w.dict(m);
                });
        for (const Dict& o : doc.render_objects) w.chunk("rOBJ", [&] { w.dict(o); });
        for (const CameraSlot& c : doc.cameras)
            w.chunk("rCAM", [&] {
                w.i32(c.id);
                w.dict(c.attributes);
            });
        for (const RawChunk& c : *doc.extra_chunks) {
            w.text(c.id);
            w.i32(Writer::size_of(c.content.size()));
            w.i32(Writer::size_of(c.children.size()));
            w.raw(c.content);
            w.raw(c.children);
        }
    });
    return std::move(w).take();
}

std::vector<std::byte> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw FileError("cannot open " + to_utf8(path));
    const auto size = static_cast<std::streamoff>(in.tellg());
    std::vector<std::byte> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) throw FileError("cannot read " + to_utf8(path));
    return bytes;
}

namespace {

// Waits until the disk has the file. Some network drives cannot tell, and that is no failure.
bool reaches_disk(const std::filesystem::path& path) {
#ifdef _WIN32
    const int file = _wopen(path.c_str(), _O_RDWR);
    if (file < 0) return false;
    const bool done = _commit(file) == 0 || errno == EINVAL;
    _close(file);
#else
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0) return false;
    const bool done = fsync(file) == 0 || errno == EINVAL || errno == ENOTSUP;
    close(file);
#endif
    return done;
}

}  // namespace

void write_file(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::error_code error;
    // A link stays one, and what it leads to is replaced.
    const std::filesystem::path target = std::filesystem::is_symlink(path, error) ? std::filesystem::weakly_canonical(path) : path;
    std::filesystem::path temp = target;
    temp += ".tmp";
    const auto fail = [&](const std::string& what) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        throw FileError(what);
    };
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            out.close();
            fail("cannot write " + to_utf8(temp));
        }
    }
    if (!reaches_disk(temp)) fail("cannot write " + to_utf8(temp));
    if (const auto before = std::filesystem::status(target, error); std::filesystem::exists(before)) {
        std::filesystem::permissions(temp, before.permissions(), error);
        if (error) fail("cannot replace " + to_utf8(path) + ": " + error.message());
    }
    std::filesystem::rename(temp, target, error);
    if (error) fail("cannot replace " + to_utf8(path) + ": " + error.message());
}

void write_text(const std::filesystem::path& path, std::string_view text) { write_file(path, std::as_bytes(std::span(text))); }

}  // namespace vxl
