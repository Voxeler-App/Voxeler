#include "vxlr_io.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>

#include "checksum.hpp"
#include "parallel.hpp"
#include "scene.hpp"
#include "scene_io.hpp"
#include "vox_io.hpp"
#include "voxel_coder.hpp"

namespace vxl {
namespace {

constexpr std::string_view kMagic = "VXLR";
constexpr int32_t kVersion = 1;

constexpr std::string_view kPalette = "PALT", kMaterials = "MATL", kModel = "MODL", kNodes = "NODE", kRender = "RSET", kViews = "VIEW", kVox = "VOXF", kEnd = "END ";
constexpr char kTransform = 'T', kGroup = 'G', kShape = 'S';

size_t groups_of(size_t blocks) { return (blocks + kGroupBlocks - 1) / kGroupBlocks; }

std::span<const std::byte> bytes_of(std::string_view s) { return std::as_bytes(std::span(s.data(), s.size())); }

// Writing

// The checksum also covers the name and the size.
void add_part(SceneWriter& file, std::string_view name, std::span<const std::byte> content) {
    const uint64_t size = content.size();
    file.text(name);
    file.number(size);
    file.number(crc32(content, crc32(std::as_bytes(std::span(&size, 1)), crc32(bytes_of(name)))));
    file.raw(content);
}

template <typename Fill>
void add_part_of(SceneWriter& file, std::string_view name, const Fill& fill) {
    SceneWriter content;
    fill(content);
    add_part(file, name, content.written());
}

// Seven bits in each byte, the lowest first. All but the last have the eighth bit set.
void write_short(SceneWriter& w, uint32_t value) {
    for (; value >= 0x80; value >>= 7) w.number(static_cast<uint8_t>(value | 0x80));
    w.number(static_cast<uint8_t>(value));
}

void write_vector(SceneWriter& w, Vec3i v) {
    for (int a = 0; a < 3; ++a) w.i32(v[a]);
}

// Each kind once, then which one every color has.
void write_materials(SceneWriter& w, const Materials& materials) {
    std::map<Dict, uint8_t> numbers;
    std::vector<const Dict*> kinds;
    std::array<uint8_t, 256> of_color{};
    for (size_t c = 0; c < materials.size(); ++c) {
        const auto [it, added] = numbers.emplace(materials[c], static_cast<uint8_t>(kinds.size()));
        if (added) kinds.push_back(&materials[c]);
        of_color[c] = it->second;
    }
    w.count(kinds.size());
    for (const Dict* d : kinds) w.dict(*d);
    w.raw(std::as_bytes(std::span(of_color)));
}

void write_node(SceneWriter& w, const TransformNode& t) {
    w.number(kTransform);
    w.dict(t.attributes);
    w.i32(t.child);
    w.count(t.keys.size());
    for (const TransformKey& k : t.keys) {
        w.i32(k.frame);
        w.number(encode_rotation(k.transform.rotation));
        write_vector(w, k.transform.translation);
        w.dict(k.extra);
    }
}

void write_node(SceneWriter& w, const GroupNode& g) {
    w.number(kGroup);
    w.dict(g.attributes);
    w.count(g.children.size());
    for (const int c : g.children) w.i32(c);
}

void write_node(SceneWriter& w, const ShapeNode& s) {
    w.number(kShape);
    w.dict(s.attributes);
    w.count(s.keys.size());
    for (const ModelKey& k : s.keys) {
        w.i32(k.frame);
        w.i32(k.model);
        w.dict(k.extra);
    }
}

void write_model(SceneWriter& w, const VoxelModel& model, std::span<const PlacedBlock> blocks, std::span<const std::vector<std::byte>> groups) {
    write_vector(w, model.size());
    w.count(blocks.size());
    // How many blocks are skipped before each one.
    size_t next = 0;
    for (const PlacedBlock& b : blocks) {
        const size_t at = offset_in(model.blocks(), b.at);
        write_short(w, static_cast<uint32_t>(at - next));
        next = at + 1;
    }
    for (const std::vector<std::byte>& g : groups) w.count(g.size());
    for (const std::vector<std::byte>& g : groups) w.raw(g);
}

void write_models(SceneWriter& file, const std::vector<ModelPtr>& models) {
    struct Group {
        size_t model, first;
    };
    std::vector<std::vector<PlacedBlock>> blocks;
    std::vector<Group> groups;
    for (const ModelPtr& m : models) {
        blocks.push_back(blocks_of(*m));
        for (size_t first = 0; first < blocks.back().size(); first += kGroupBlocks) groups.push_back({blocks.size() - 1, first});
    }
    std::vector<std::vector<std::byte>> bytes(groups.size());
    parallel_for(static_cast<int>(groups.size()), [&](int i) {
        const auto [model, first] = groups[static_cast<size_t>(i)];
        const std::span<const PlacedBlock> all = blocks[model];
        bytes[static_cast<size_t>(i)] = packed(all.subspan(first, std::min(kGroupBlocks, all.size() - first)));
    });
    size_t done = 0;
    for (size_t m = 0; m < models.size(); ++m) {
        const size_t count = groups_of(blocks[m].size());
        add_part_of(file, kModel, [&](SceneWriter& w) { write_model(w, *models[m], blocks[m], std::span(bytes).subspan(done, count)); });
        done += count;
    }
}

// Reading

struct Part {
    std::string name;
    std::span<const std::byte> content;
};

Part next_part(SceneReader& file) {
    constexpr int64_t kHeader = 12;
    const std::span<const std::byte> header = file.take(kHeader, "part header");
    SceneReader r(header);
    Part part;
    part.name = r.text(4, "part name");
    const auto size = r.number<int64_t>("part size");
    const auto checksum = file.number<uint32_t>("checksum");
    part.content = file.take(size, "part " + part.name);
    if (crc32(part.content, crc32(header)) != checksum) throw VoxFormatError("the file is damaged in part " + part.name);
    return part;
}

int32_t read_within(SceneReader& r, std::string_view what, int low, int high) {
    const int32_t value = r.i32(what);
    if (value < low || value > high) throw VoxFormatError(std::string(what) + " out of range: " + std::to_string(value));
    return value;
}

Vec3i read_vector(SceneReader& r, std::string_view what, int low, int high) {
    Vec3i v;
    for (int a = 0; a < 3; ++a) v[a] = read_within(r, what, low, high);
    return v;
}

uint32_t read_short(SceneReader& r, std::string_view what) {
    uint32_t value = 0;
    for (int shift = 0; shift < 32; shift += 7) {
        const auto b = r.number<uint8_t>(what);
        value |= static_cast<uint32_t>(b & 0x7f) << shift;
        if (b < 0x80) return value;
    }
    throw VoxFormatError("number too long for " + std::string(what));
}

Palette read_palette(SceneReader& r) { return r.number<Palette>("palette"); }

Materials read_materials(SceneReader& r) {
    std::vector<Dict> kinds;
    const int32_t n = r.count(4, "materials");
    for (int32_t i = 0; i < n; ++i) kinds.push_back(r.dict("material"));
    Materials out;
    for (Dict& m : out) {
        const auto kind = r.number<uint8_t>("material of a color");
        if (kind >= kinds.size()) throw VoxFormatError("missing material " + std::to_string(kind));
        m = kinds[kind];
    }
    return out;
}

SceneNode read_node(SceneReader& r) {
    const char kind = r.number<char>("node kind");
    Dict attributes = r.dict("node attributes");
    if (kind == kTransform) {
        TransformNode n{std::move(attributes), r.i32("child id"), {}};
        const int32_t frames = r.count(21, "frames");
        if (frames < 1) throw VoxFormatError("transform node without frames");
        for (int32_t i = 0; i < frames; ++i) {
            TransformKey k;
            k.frame = read_within(r, "frame", 0, kMaxFrame);
            k.transform.rotation = decode_rotation(r.number<uint8_t>("rotation"));
            k.transform.translation = read_vector(r, "translation", -kMaxPosition, kMaxPosition);
            k.extra = r.dict("frame attributes");
            n.keys.push_back(std::move(k));
        }
        sort_by_frame(n.keys);
        return n;
    }
    if (kind == kGroup) {
        GroupNode n{std::move(attributes), {}};
        const int32_t children = r.count(4, "children");
        for (int32_t i = 0; i < children; ++i) n.children.push_back(r.i32("child id"));
        return n;
    }
    if (kind != kShape) throw VoxFormatError("unknown kind of node: " + std::to_string(kind));
    ShapeNode n{std::move(attributes), {}};
    const int32_t models = r.count(12, "shape models");
    if (models < 1) throw VoxFormatError("shape node without models");
    for (int32_t i = 0; i < models; ++i) {
        ModelKey k;
        k.frame = read_within(r, "frame", 0, kMaxFrame);
        k.model = r.i32("model id");
        k.extra = r.dict("model attributes");
        n.keys.push_back(std::move(k));
    }
    sort_by_frame(n.keys);
    return n;
}

void read_nodes(Document& doc, SceneReader& r) {
    const int32_t n = r.count(13, "nodes");
    for (int32_t i = 0; i < n; ++i) {
        const int32_t id = r.i32("node id");
        insert_node(doc, id, read_node(r));
    }
}

// A model whose blocks are there, but still empty.
struct PackedModel {
    std::shared_ptr<VoxelModel> model;
    std::vector<Vec3i> places;
    std::vector<Block*> blocks;
    std::vector<std::span<const std::byte>> groups;
};

PackedModel read_model(SceneReader& r, size_t free_bytes) {
    const Vec3i size = read_vector(r, "model size", 1, kMaxModelSize);
    if (volume(size) > kMaxModelSpace) throw VoxFormatError("a model is too large");
    PackedModel out{std::make_shared<VoxelModel>(size), {}, {}, {}};
    const auto count = static_cast<size_t>(r.count(1, "blocks"));
    if (count > kMaxBlocks || out.model->bytes() + count * sizeof(Block) > free_bytes) throw VoxFormatError("the models need too much memory");
    const Vec3i blocks = out.model->blocks();
    int64_t next = 0;
    for (size_t i = 0; i < count; ++i) {
        const int64_t at = next + read_short(r, "place of a block");
        if (at >= volume(blocks)) throw VoxFormatError("block outside model");
        const int64_t row = at / blocks.x;
        out.places.push_back({static_cast<int>(at % blocks.x), static_cast<int>(row % blocks.y), static_cast<int>(row / blocks.y)});
        out.blocks.push_back(&out.model->edit_block(out.places.back()));
        next = at + 1;
    }
    std::vector<int32_t> sizes;
    for (size_t i = 0; i < groups_of(count); ++i) sizes.push_back(r.i32("size of packed voxels"));
    for (const int32_t s : sizes) out.groups.push_back(r.take(s, "packed voxels"));
    return out;
}

bool ends_inside(const Block& cells, Vec3i place, Vec3i size) {
    const Box whole = block_box(place), inside = overlap(whole, {{}, size});
    if (whole == inside) return true;
    bool ok = true;
    for_each_cell({kBlockSize, kBlockSize, kBlockSize}, [&](Vec3i p) {
        const Vec3i at = whole.lo + p;
        ok = ok && (cells[cell_in_block(p)] == 0 || (at.x < inside.hi.x && at.y < inside.hi.y && at.z < inside.hi.z));
    });
    return ok;
}

std::vector<ModelPtr> unpacked(std::vector<PackedModel> models) {
    std::vector<std::pair<size_t, size_t>> groups;
    for (size_t m = 0; m < models.size(); ++m)
        for (size_t g = 0; g < models[m].groups.size(); ++g) groups.emplace_back(m, g);
    parallel_for(static_cast<int>(groups.size()), [&](int i) {
        const auto [m, g] = groups[static_cast<size_t>(i)];
        const PackedModel& p = models[m];
        const size_t first = g * kGroupBlocks, count = std::min(kGroupBlocks, p.blocks.size() - first);
        unpack(p.groups[g], std::span(p.blocks).subspan(first, count));
        for (size_t b = first; b < first + count; ++b)
            if (!ends_inside(*p.blocks[b], p.places[b], p.model->size())) throw VoxFormatError("voxel outside model");
    });
    std::vector<ModelPtr> out;
    for (PackedModel& p : models) {
        for (const Vec3i place : p.places) p.model->drop_if_empty(place);
        out.push_back(std::move(p.model));
    }
    return out;
}

std::vector<std::byte> read_bytes(SceneReader& r, std::string_view what) {
    const auto bytes = r.take(r.i32(what), what);
    return {bytes.begin(), bytes.end()};
}

// What only a .vox file has, so that it can be written again.
void read_vox_rest(Document& doc, SceneReader& r) {
    doc.version = r.i32("version");
    std::vector<RawChunk> chunks;
    const int32_t n = r.count(12, "chunks");
    for (int32_t i = 0; i < n; ++i) {
        RawChunk c;
        c.id = r.text(4, "chunk id");
        c.content = read_bytes(r, "chunk");
        c.children = read_bytes(r, "children of a chunk");
        chunks.push_back(std::move(c));
    }
    doc.extra_chunks = std::make_shared<std::vector<RawChunk>>(std::move(chunks));
}

}  // namespace

std::vector<std::byte> write_vxlr(const Document& scene) {
    const Document doc = with_low_ids(scene);
    size_t bytes = 0;
    for (const ModelPtr& m : doc.models) bytes += m->bytes();
    if (bytes > kMaxSceneBytes) throw VoxFormatError("the scene needs too much memory to be opened again");
    SceneWriter file;
    file.text(kMagic);
    file.i32(kVersion);
    add_part_of(file, kPalette, [&](SceneWriter& w) { w.number(doc.palette); });
    add_part_of(file, kMaterials, [&](SceneWriter& w) { write_materials(w, *doc.materials); });
    add_part_of(file, kNodes, [&](SceneWriter& w) {
        w.count(doc.nodes.size());
        for (const auto& [id, node] : doc.nodes) {
            w.i32(id);
            std::visit([&](const auto& n) { write_node(w, n); }, node);
        }
    });
    add_part_of(file, kRender, [&](SceneWriter& w) {
        w.count(doc.render_objects.size());
        for (const Dict& o : doc.render_objects) w.dict(o);
    });
    add_part_of(file, kViews, [&](SceneWriter& w) {
        w.count(doc.cameras.size());
        for (const CameraSlot& c : doc.cameras) {
            w.i32(c.id);
            w.dict(c.attributes);
        }
    });
    add_part_of(file, kVox, [&](SceneWriter& w) {
        w.i32(doc.version);
        w.count(doc.extra_chunks->size());
        for (const RawChunk& c : *doc.extra_chunks) {
            w.text(c.id);
            for (const std::vector<std::byte>* data : {&c.content, &c.children}) {
                w.count(data->size());
                w.raw(*data);
            }
        }
    });
    write_models(file, doc.models);
    add_part(file, kEnd, {});
    return std::move(file).take();
}

Document read_vxlr(std::span<const std::byte> bytes) {
    SceneReader file(bytes);
    if (bytes.size() < 8 || file.text(4, "magic") != kMagic) throw VoxFormatError("not a voxel scene");
    if (file.i32("version") != kVersion) throw VoxFormatError("the file was made by a newer version of Voxeler");
    Document doc;
    std::vector<PackedModel> models;
    size_t total_bytes = 0;
    std::set<std::string, std::less<>> seen;
    for (Part part = next_part(file); part.name != kEnd; part = next_part(file)) {
        SceneReader r(part.content);
        if (!seen.insert(part.name).second && part.name != kModel) throw VoxFormatError("part " + part.name + " is there twice");
        if (part.name == kPalette) {
            doc.palette = read_palette(r);
        } else if (part.name == kMaterials) {
            doc.materials = std::make_shared<Materials>(read_materials(r));
        } else if (part.name == kNodes) {
            read_nodes(doc, r);
        } else if (part.name == kRender) {
            const int32_t n = r.count(4, "render objects");
            for (int32_t i = 0; i < n; ++i) doc.render_objects.push_back(r.dict("render object"));
        } else if (part.name == kViews) {
            const int32_t n = r.count(8, "views");
            for (int32_t i = 0; i < n; ++i) {
                const int32_t id = r.i32("view id");
                doc.cameras.push_back({id, r.dict("view")});
            }
        } else if (part.name == kVox) {
            read_vox_rest(doc, r);
        } else if (part.name == kModel) {
            models.push_back(read_model(r, kMaxSceneBytes - total_bytes));
            total_bytes += models.back().model->bytes();
        } else {
            // Going on would lose it when the scene is saved.
            throw VoxFormatError("the file was made by a newer version of Voxeler, which added " + part.name);
        }
        if (!r.done()) throw VoxFormatError("part " + part.name + " is longer than what is in it");
    }
    if (!file.done()) throw VoxFormatError("the file goes on after its end");
    for (const std::string_view name : {kPalette, kMaterials, kNodes, kModel})
        if (!seen.contains(name)) throw VoxFormatError("the file has no part " + std::string(name));
    doc.models = unpacked(std::move(models));
    keep_reached_nodes(doc);
    give_root_a_group(doc);
    if (const auto problem = beyond_limits(doc)) throw VoxFormatError(*problem);
    return doc;
}

Document read_scene(std::span<const std::byte> bytes) {
    const std::span<const std::byte> magic = bytes_of(kMagic);
    const bool own = bytes.size() >= magic.size() && std::equal(magic.begin(), magic.end(), bytes.begin());
    return own ? read_vxlr(bytes) : read_vox(bytes);
}

}  // namespace vxl
