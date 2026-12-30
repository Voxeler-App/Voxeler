#include "vox_io.hpp"

#include "paths.hpp"

#include <charconv>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string_view>

namespace vxl {
namespace {

constexpr int64_t kMaxTotalCells = int64_t{1} << 31;
constexpr int kMaxNodeDepth = 256;

int parse_int(std::string_view text, std::string_view what) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        throw VoxFormatError("bad integer for " + std::string(what) + ": '" + std::string(text) + "'");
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
    void u8(uint8_t v) { out_.push_back(static_cast<std::byte>(v)); }
    void raw(std::span<const std::byte> b) { out_.insert(out_.end(), b.begin(), b.end()); }
    void text(std::string_view s) { raw(std::as_bytes(std::span(s.data(), s.size()))); }
    void string(std::string_view s) {
        i32(static_cast<int32_t>(s.size()));
        text(s);
    }
    void dict(const Dict& d) {
        i32(static_cast<int32_t>(d.size()));
        for (const auto& [k, v] : d) {
            string(k);
            string(v);
        }
    }
    void chunk(std::string_view id, std::span<const std::byte> content, std::span<const std::byte> children) {
        text(id);
        i32(static_cast<int32_t>(content.size()));
        i32(static_cast<int32_t>(children.size()));
        raw(content);
        raw(children);
    }
    const std::vector<std::byte>& bytes() const { return out_; }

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
        t[a] = parse_int(part, "translation");
    }
    return t;
}

TransformKey parse_transform_key(Dict d) {
    TransformKey key;
    if (const std::string r = take_attribute(d, "_r"); !r.empty()) {
        const int bits = parse_int(r, "rotation");
        if (bits < 0 || bits > 127) throw VoxFormatError("rotation out of range: " + r);
        key.transform.rotation = decode_rotation(static_cast<uint8_t>(bits));
    }
    if (const std::string t = take_attribute(d, "_t"); !t.empty()) key.transform.translation = parse_translation(t);
    if (const std::string f = take_attribute(d, "_f"); !f.empty()) key.frame = parse_int(f, "frame");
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
    const int32_t n = r.count(4, "voxels");
    const auto data = r.take(int64_t{n} * 4, "voxels");
    for (size_t i = 0; i < data.size(); i += 4) {
        const Vec3i p{std::to_integer<int>(data[i]), std::to_integer<int>(data[i + 1]), std::to_integer<int>(data[i + 2])};
        if (!model->contains(p))
            throw VoxFormatError("voxel outside model: " + std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z));
        model->set(p, std::to_integer<uint8_t>(data[i + 3]));
    }
    return model;
}

void insert_node(Document& doc, int id, SceneNode node) {
    if (id < 0) throw VoxFormatError("negative node id " + std::to_string(id));
    if (!doc.nodes.emplace(id, std::move(node)).second) throw VoxFormatError("duplicate node id " + std::to_string(id));
}

void read_node(Document& doc, const Chunk& c) {
    Reader r(c.content);
    const int id = r.i32("node id");
    Dict attributes = r.dict("node attributes");
    if (c.id == "nTRN") {
        TransformNode n;
        n.attributes = std::move(attributes);
        n.child = r.i32("child id");
        r.i32("reserved");
        n.layer = r.i32("layer id");
        const int32_t frames = r.count(4, "frames");
        if (frames < 1) throw VoxFormatError("transform node without frames: " + std::to_string(id));
        n.keys.clear();
        for (int32_t i = 0; i < frames; ++i) n.keys.push_back(parse_transform_key(r.dict("frame")));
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
            if (const std::string f = take_attribute(key.extra, "_f"); !f.empty()) key.frame = parse_int(f, "frame");
            n.keys.push_back(std::move(key));
        }
        insert_node(doc, id, std::move(n));
    }
}

void validate_node(const Document& doc, int id, int depth, std::set<int>& seen) {
    if (depth > kMaxNodeDepth) throw VoxFormatError("scene graph too deep");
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

// Files from before the scene graph existed only list models. Lay them out along x.
void build_default_scene(Document& doc) {
    TransformNode root;
    root.child = 1;
    root.layer = -1;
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
    int64_t total_cells = 0;
    bool has_palette = false;
    Reader r(main.children);
    while (!r.done()) {
        const Chunk c = next_chunk(r);
        Reader content(c.content);
        if (c.id == "SIZE") {
            Vec3i size;
            for (int a = 0; a < 3; ++a) {
                size[a] = content.i32("model size");
                if (size[a] < 1 || size[a] > kMaxModelSize) throw VoxFormatError("model size out of range: " + std::to_string(size[a]));
            }
            total_cells += volume(size);
            if (total_cells > kMaxTotalCells) throw VoxFormatError("models exceed total cell limit");
            sizes.push_back(size);
        } else if (c.id == "XYZI") {
            if (doc.models.size() >= sizes.size()) throw VoxFormatError("XYZI chunk without SIZE");
            doc.models.push_back(parse_voxels(sizes[doc.models.size()], content));
        } else if (c.id == "RGBA") {
            const auto data = content.take(1024, "palette");
            for (size_t i = 0; i < 256; ++i) {
                const auto channel = [&](size_t k) { return std::to_integer<uint8_t>(data[i * 4 + k]); };
                doc.palette[(i + 1) % 256] = {channel(0), channel(1), channel(2), channel(3)};
            }
            has_palette = true;
        } else if (c.id == "nTRN" || c.id == "nGRP" || c.id == "nSHP") {
            read_node(doc, c);
        } else if (c.id == "MATL") {
            const int id = content.i32("material id");
            if (id < 0 || id > 256) throw VoxFormatError("material id out of range: " + std::to_string(id));
            doc.materials[static_cast<size_t>(id % 256)] = content.dict("material");
        } else if (c.id == "LAYR") {
            Layer layer;
            layer.id = content.i32("layer id");
            layer.attributes = content.dict("layer");
            doc.layers.push_back(std::move(layer));
        } else if (c.id == "rOBJ") {
            doc.render_objects.push_back(content.dict("render object"));
        } else if (c.id == "rCAM") {
            CameraSlot camera;
            camera.id = content.i32("camera id");
            camera.attributes = content.dict("camera");
            doc.cameras.push_back(std::move(camera));
        } else if (c.id != "PACK") {
            doc.extra_chunks.push_back({c.id, {c.content.begin(), c.content.end()}, {c.children.begin(), c.children.end()}});
        }
    }
    if (doc.models.size() != sizes.size()) throw VoxFormatError("SIZE chunk without XYZI");
    if (doc.models.empty()) throw VoxFormatError("file has no models");
    if (!has_palette) doc.palette = vox_fallback_palette();
    if (doc.nodes.empty()) build_default_scene(doc);
    std::set<int> seen;
    validate_node(doc, kRootNode, 0, seen);
    return doc;
}

std::vector<std::byte> write_vox(const Document& doc) {
    Writer body;
    const auto add = [&](std::string_view id, const auto& fill) {
        Writer w;
        fill(w);
        body.chunk(id, w.bytes(), {});
    };
    for (const ModelPtr& m : doc.models) {
        add("SIZE", [&](Writer& w) {
            for (int a = 0; a < 3; ++a) w.i32(m->size()[a]);
        });
        add("XYZI", [&](Writer& w) {
            int32_t count = 0;
            for_each_voxel(*m, [&](Vec3i, uint8_t) { ++count; });
            w.i32(count);
            for_each_voxel(*m, [&](Vec3i p, uint8_t c) {
                w.u8(static_cast<uint8_t>(p.x));
                w.u8(static_cast<uint8_t>(p.y));
                w.u8(static_cast<uint8_t>(p.z));
                w.u8(c);
            });
        });
    }
    for (const auto& [node_id, node] : doc.nodes) {
        const int id = node_id;
        if (const auto* t = std::get_if<TransformNode>(&node)) {
            add("nTRN", [&](Writer& w) {
                w.i32(id);
                w.dict(t->attributes);
                w.i32(t->child);
                w.i32(-1);
                w.i32(t->layer);
                w.i32(static_cast<int32_t>(t->keys.size()));
                for (const TransformKey& k : t->keys) w.dict(transform_key_dict(k));
            });
        } else if (const auto* g = std::get_if<GroupNode>(&node)) {
            add("nGRP", [&](Writer& w) {
                w.i32(id);
                w.dict(g->attributes);
                w.i32(static_cast<int32_t>(g->children.size()));
                for (const int c : g->children) w.i32(c);
            });
        } else {
            const auto& s = std::get<ShapeNode>(node);
            add("nSHP", [&](Writer& w) {
                w.i32(id);
                w.dict(s.attributes);
                w.i32(static_cast<int32_t>(s.keys.size()));
                for (const ModelKey& k : s.keys) {
                    w.i32(k.model);
                    Dict d = k.extra;
                    if (k.frame != 0) d["_f"] = std::to_string(k.frame);
                    w.dict(d);
                }
            });
        }
    }
    for (const Layer& l : doc.layers)
        add("LAYR", [&](Writer& w) {
            w.i32(l.id);
            w.dict(l.attributes);
            w.i32(-1);
        });
    add("RGBA", [&](Writer& w) {
        for (size_t i = 0; i < 256; ++i) {
            const Rgba c = doc.palette[(i + 1) % 256];
            for (const uint8_t v : {c.r, c.g, c.b, c.a}) w.u8(v);
        }
    });
    for (size_t i = 1; i <= 256; ++i)
        if (const Dict& m = doc.materials[i % 256]; !m.empty())
            add("MATL", [&](Writer& w) {
                w.i32(static_cast<int32_t>(i));
                w.dict(m);
            });
    for (const Dict& o : doc.render_objects) add("rOBJ", [&](Writer& w) { w.dict(o); });
    for (const CameraSlot& c : doc.cameras)
        add("rCAM", [&](Writer& w) {
            w.i32(c.id);
            w.dict(c.attributes);
        });
    for (const RawChunk& c : doc.extra_chunks) body.chunk(c.id, c.content, c.children);

    Writer file;
    file.text("VOX ");
    file.i32(doc.version);
    file.chunk("MAIN", {}, body.bytes());
    return file.bytes();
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

void write_file(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::filesystem::path temp = path;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) throw FileError("cannot write " + to_utf8(temp));
    }
    std::error_code error;
    std::filesystem::rename(temp, path, error);
    if (error) throw FileError("cannot replace " + to_utf8(path) + ": " + error.message());
}

}  // namespace vxl
