#include "import.hpp"

#include <bit>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <map>
#include <optional>
#include <sstream>

#include "scene.hpp"

namespace vxl {
namespace {

constexpr size_t kMaxVoxels = 32u << 20;
constexpr int kMaxExtent = 4096;
constexpr size_t kMaxCells = 512u << 20;

class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> bytes) : bytes_(bytes) {}

    template <typename T>
    T read() {
        T v{};
        std::memcpy(&v, take(sizeof(T)).data(), sizeof(T));
        return v;
    }
    std::span<const std::byte> take(size_t n) {
        if (n > bytes_.size() - at_) throw ImportError("the file ends too early");
        const auto part = bytes_.subspan(at_, n);
        at_ += n;
        return part;
    }
    size_t remaining() const { return bytes_.size() - at_; }

private:
    std::span<const std::byte> bytes_;
    size_t at_ = 0;
};

void add_voxel(std::vector<ColoredVoxel>& out, const ColoredVoxel& v) {
    if (out.size() >= kMaxVoxels) throw ImportError("more than " + std::to_string(kMaxVoxels) + " voxels");
    out.push_back(v);
}

struct CloudPoint {
    std::array<double, 3> position{};
    Rgba color{200, 200, 200, 255};
};

std::vector<ColoredVoxel> voxels_from_points(const std::vector<CloudPoint>& points, int longest_side) {
    if (points.empty()) throw ImportError("the file has no points");
    std::array<double, 3> low = points.front().position, high = low;
    for (const CloudPoint& p : points)
        for (size_t a = 0; a < 3; ++a) {
            if (!std::isfinite(p.position[a])) throw ImportError("a point has an invalid position");
            low[a] = std::min(low[a], p.position[a]);
            high[a] = std::max(high[a], p.position[a]);
        }
    const double extent = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
    const double scale = longest_side > 0 && extent > 0.0 ? (static_cast<double>(longest_side) - 0.001) / extent : 1.0;
    if (extent * scale > kMaxExtent) throw ImportError("the points span " + std::to_string(static_cast<int64_t>(std::min(extent, 1e15))) + " voxels. Import them at a smaller size.");
    std::vector<ColoredVoxel> out;
    for (const CloudPoint& p : points) {
        Vec3i cell;
        for (int a = 0; a < 3; ++a) {
            const auto i = static_cast<size_t>(a);
            cell[a] = static_cast<int>(longest_side > 0 ? std::floor((p.position[i] - low[i]) * scale) : std::floor(p.position[i]) - std::floor(low[i]));
        }
        add_voxel(out, {cell, p.color});
    }
    return out;
}

enum class PlyType { Int8, UInt8, Int16, UInt16, Int32, UInt32, Float, Double };

PlyType ply_type(const std::string& name) {
    static const std::map<std::string, PlyType> types{
        {"char", PlyType::Int8}, {"int8", PlyType::Int8}, {"uchar", PlyType::UInt8}, {"uint8", PlyType::UInt8}, {"short", PlyType::Int16}, {"int16", PlyType::Int16},
        {"ushort", PlyType::UInt16}, {"uint16", PlyType::UInt16}, {"int", PlyType::Int32}, {"int32", PlyType::Int32}, {"uint", PlyType::UInt32}, {"uint32", PlyType::UInt32},
        {"float", PlyType::Float}, {"float32", PlyType::Float}, {"double", PlyType::Double}, {"float64", PlyType::Double}};
    const auto it = types.find(name);
    if (it == types.end()) throw ImportError("unknown PLY type " + name.substr(0, 40));
    return it->second;
}

double read_number(ByteReader& in, PlyType type) {
    switch (type) {
        case PlyType::Int8: return in.read<int8_t>();
        case PlyType::UInt8: return in.read<uint8_t>();
        case PlyType::Int16: return in.read<int16_t>();
        case PlyType::UInt16: return in.read<uint16_t>();
        case PlyType::Int32: return in.read<int32_t>();
        case PlyType::UInt32: return in.read<uint32_t>();
        case PlyType::Float: return static_cast<double>(in.read<float>());
        case PlyType::Double: return in.read<double>();
    }
    throw ImportError("unknown PLY type");
}

uint8_t channel(double v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0, 255.0))); }

// Reads the next number and moves past it.
std::optional<double> next_number(const char*& at) {
    char* end = nullptr;
    const double v = std::strtod(at, &end);
    if (end == at) return std::nullopt;
    at = end;
    return v;
}

}  // namespace

std::vector<ColoredVoxel> read_qubicle(std::span<const std::byte> bytes) {
    static_assert(std::endian::native == std::endian::little);
    constexpr uint32_t kRepeat = 2, kNextSlice = 6;
    ByteReader in(bytes);
    if (in.read<uint32_t>() != 257u) throw ImportError("not a Qubicle Binary 1.1 file");
    const bool blue_first = in.read<uint32_t>() == 1u, right_handed = in.read<uint32_t>() == 1u, compressed = in.read<uint32_t>() == 1u;
    in.read<uint32_t>();
    const uint32_t matrices = in.read<uint32_t>();
    std::vector<ColoredVoxel> out;
    for (uint32_t m = 0; m < matrices; ++m) {
        in.take(in.read<uint8_t>());
        std::array<int, 3> size{}, position{};
        for (int& s : size) {
            s = in.read<int32_t>();
            if (s < 0 || s > kMaxExtent) throw ImportError("matrix size out of range: " + std::to_string(s));
        }
        for (int& p : position) {
            p = in.read<int32_t>();
            if (std::abs(static_cast<int64_t>(p)) > 1'000'000) throw ImportError("matrix position out of range: " + std::to_string(p));
        }
        const int64_t slice = int64_t{size[0]} * size[1];
        const auto add = [&](int64_t index, int z, uint32_t c) {
            if (index >= slice) throw ImportError("a matrix has too many voxels");
            if ((c >> 24) == 0u) return;
            const int x = static_cast<int>(index % size[0]) + position[0], y = static_cast<int>(index / size[0]) + position[1];
            const int depth = z + position[2];
            const auto r = static_cast<uint8_t>(c), g = static_cast<uint8_t>(c >> 8), b = static_cast<uint8_t>(c >> 16);
            // Qubicle is y-up.
            add_voxel(out, {{x, right_handed ? -depth : depth, y}, blue_first ? Rgba{b, g, r, 255} : Rgba{r, g, b, 255}});
        };
        for (int z = 0; z < size[2]; ++z) {
            int64_t index = 0;
            if (!compressed) {
                if (static_cast<size_t>(slice) > in.remaining() / 4) throw ImportError("the file ends too early");
                for (; index < slice; ++index) add(index, z, in.read<uint32_t>());
                continue;
            }
            for (uint32_t code = in.read<uint32_t>(); code != kNextSlice; code = in.read<uint32_t>()) {
                if (code != kRepeat) {
                    add(index++, z, code);
                    continue;
                }
                const uint32_t count = in.read<uint32_t>(), color = in.read<uint32_t>();
                if (count > slice - index) throw ImportError("a matrix has too many voxels");
                for (uint32_t i = 0; i < count; ++i) add(index++, z, color);
            }
        }
    }
    return out;
}

std::vector<ColoredVoxel> read_xyz(const std::string& text, int longest_side) {
    std::vector<CloudPoint> points;
    std::istringstream in(text);
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        const size_t start = line.find_first_not_of(" \t\r");
        if (start == std::string::npos || line[start] == '#') continue;
        for (char& c : line)
            if (c == ',' || c == ';') c = ' ';
        std::array<double, 6> v{};
        size_t found = 0;
        for (const char* at = line.c_str(); found < v.size(); ++found) {
            const auto n = next_number(at);
            if (!n) break;
            v[found] = *n;
        }
        if (found < 3) throw ImportError("line " + std::to_string(number) + " is not a point");
        CloudPoint p{{v[0], v[1], v[2]}};
        if (found == 6) p.color = {channel(v[3]), channel(v[4]), channel(v[5]), 255};
        if (points.size() >= kMaxVoxels) throw ImportError("too many points");
        points.push_back(p);
    }
    return voxels_from_points(points, longest_side);
}

std::vector<ColoredVoxel> read_ply(std::span<const std::byte> bytes, int longest_side) {
    ByteReader in(bytes);
    const auto next_line = [&] {
        std::string line;
        for (char c = in.read<char>(); c != '\n'; c = in.read<char>()) {
            if (line.size() > 1000) throw ImportError("the PLY header is damaged");
            line += c;
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return line;
    };
    if (next_line() != "ply") throw ImportError("not a PLY file");
    struct Property {
        PlyType type;
        int role;  // position in kRoles, or past its end
    };
    constexpr std::array<std::string_view, 9> kRoles{"x", "y", "z", "red", "green", "blue", "r", "g", "b"};
    std::vector<Property> properties;
    bool binary = false, in_vertices = false, seen_vertices = false;
    uint64_t count = 0;
    for (std::string line = next_line(); line != "end_header"; line = next_line()) {
        std::istringstream row(line);
        std::string word;
        row >> word;
        if (word == "format") {
            std::string format;
            row >> format;
            if (format != "ascii" && format != "binary_little_endian") throw ImportError("unsupported PLY format " + format.substr(0, 40));
            binary = format != "ascii";
        } else if (word == "element") {
            std::string name;
            uint64_t n = 0;
            if (!(row >> name >> n)) throw ImportError("the PLY header is damaged");
            in_vertices = name == "vertex";
            if (!in_vertices && !seen_vertices && n > 0) throw ImportError("PLY vertices must come first");
            if (in_vertices) seen_vertices = true, count = n;
        } else if (word == "property" && in_vertices) {
            std::string type, name;
            if (!(row >> type >> name) || type == "list") throw ImportError("unsupported PLY vertex property");
            properties.push_back({ply_type(type), static_cast<int>(std::find(kRoles.begin(), kRoles.end(), name) - kRoles.begin())});
        }
    }
    if (count > kMaxVoxels) throw ImportError("too many points");
    for (int axis = 0; axis < 3; ++axis)
        if (std::none_of(properties.begin(), properties.end(), [&](const Property& p) { return p.role == axis; })) throw ImportError("the PLY vertices have no position");
    std::vector<CloudPoint> points;
    std::string text;
    if (!binary) {
        const auto rest = in.take(in.remaining());
        text.assign(reinterpret_cast<const char*>(rest.data()), rest.size());
    }
    const char* at = text.c_str();
    for (uint64_t i = 0; i < count; ++i) {
        CloudPoint p;
        for (const Property& property : properties) {
            const std::optional<double> number = binary ? read_number(in, property.type) : next_number(at);
            if (!number) throw ImportError("the file ends too early");
            const double v = *number;
            const bool unit_range = property.type == PlyType::Float || property.type == PlyType::Double;
            const auto shade = [&] { return channel(unit_range ? v * 255.0 : v); };
            switch (property.role) {
                case 0: case 1: case 2: p.position[static_cast<size_t>(property.role)] = v; break;
                case 3: case 6: p.color.r = shade(); break;
                case 4: case 7: p.color.g = shade(); break;
                case 5: case 8: p.color.b = shade(); break;
                default: break;
            }
        }
        points.push_back(p);
    }
    return voxels_from_points(points, longest_side);
}

std::vector<ColoredVoxel> voxels_from_heights(const Image& heights, int max_height) {
    if (heights.width > kMaxExtent || heights.height > kMaxExtent) throw ImportError("the image is larger than " + std::to_string(kMaxExtent) + " pixels");
    if (max_height < 1 || max_height > kMaxModelSize) throw InvalidArgument("height out of range: " + std::to_string(max_height));
    const auto level = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= heights.width || y >= heights.height) return 0;
        const Rgba c = heights.at(x, y);
        const float gray = (0.2126f * static_cast<float>(c.r) + 0.7152f * static_cast<float>(c.g) + 0.0722f * static_cast<float>(c.b)) / 255.0f;
        return 1 + static_cast<int>(std::lround(gray * static_cast<float>(max_height - 1)));
    };
    std::vector<ColoredVoxel> out;
    for (int y = 0; y < heights.height; ++y)
        for (int x = 0; x < heights.width; ++x) {
            const int top = level(x, y);
            // Columns only reach down to their lowest neighbor, which hides nothing and saves memory.
            const int bottom = std::min({top - 1, level(x - 1, y), level(x + 1, y), level(x, y - 1), level(x, y + 1)});
            for (int z = bottom; z < top; ++z) add_voxel(out, {{x, heights.height - 1 - y, z}, heights.at(x, y)});
        }
    return out;
}

std::vector<ColoredVoxel> voxels_from_picture(const Image& picture) {
    if (picture.width > kMaxExtent || picture.height > kMaxExtent) throw ImportError("the image is larger than " + std::to_string(kMaxExtent) + " pixels");
    std::vector<ColoredVoxel> out;
    for (int y = 0; y < picture.height; ++y)
        for (int x = 0; x < picture.width; ++x)
            if (const Rgba c = picture.at(x, y); c.a >= 128) add_voxel(out, {{x, 0, picture.height - 1 - y}, c});
    return out;
}

Document document_from_voxels(std::span<const ColoredVoxel> voxels) {
    if (voxels.empty()) throw ImportError("the file has no visible voxels");
    Vec3i low = voxels.front().cell, high = low;
    std::vector<Rgba> colors;
    colors.reserve(voxels.size());
    for (const ColoredVoxel& v : voxels) {
        low = min(low, v.cell);
        high = max(high, v.cell);
        colors.push_back(v.color);
    }
    const Vec3i extent = high - low + Vec3i{1, 1, 1};
    if (std::max({extent.x, extent.y, extent.z}) > kMaxExtent) throw ImportError("the scene spans more than " + std::to_string(kMaxExtent) + " voxels");
    Quantized q = quantize(colors, vox_fallback_palette());
    constexpr Vec3i kTile{kMaxModelSize, kMaxModelSize, kMaxModelSize};
    const Vec3i counts = (extent + kTile - Vec3i{1, 1, 1}) / kMaxModelSize;
    const auto index_of = [&](Vec3i tile) { return static_cast<size_t>(tile.x + counts.x * (tile.y + counts.y * tile.z)); };
    std::vector<std::optional<VoxelModel>> tiles(static_cast<size_t>(volume(counts)));
    size_t cells = 0;
    for (size_t i = 0; i < voxels.size(); ++i) {
        const Vec3i p = voxels[i].cell - low, tile = p / kMaxModelSize;
        std::optional<VoxelModel>& model = tiles[index_of(tile)];
        if (!model) {
            const Vec3i size = min(extent - tile * kMaxModelSize, kTile);
            cells += static_cast<size_t>(volume(size));
            if (cells > kMaxCells) throw ImportError("the voxels are spread over too much space. Import them at a smaller size.");
            model.emplace(size);
        }
        model->set(p - tile * kMaxModelSize, q.indices[i]);
    }
    Document doc = new_document({1, 1, 1});
    doc = remove_nodes(doc, std::vector<int>{2});
    doc.models.clear();
    doc.palette = q.palette;
    for_each_cell(counts, [&](Vec3i tile) {
        std::optional<VoxelModel>& model = tiles[index_of(tile)];
        if (!model) return;
        const Vec3i corner = tile * kMaxModelSize - Vec3i{extent.x / 2, extent.y / 2, 0}, pivot = model->size() / 2;
        doc = add_instance(doc, std::move(*model), corner + pivot).doc;
    });
    return doc;
}

Document with_scene(const Document& doc, const Document& other, const std::string& name) {
    std::array<bool, 256> taken = used_colors(doc);
    const std::array<bool, 256> needed = used_colors(other);
    Document out = doc;
    Materials materials = *doc.materials;
    std::array<uint8_t, 256> map{};
    const auto same_look = [&](size_t mine, size_t theirs) {
        const Rgba a = out.palette[mine], b = other.palette[theirs];
        return a.r == b.r && a.g == b.g && a.b == b.b && materials[mine] == (*other.materials)[theirs];
    };
    std::vector<size_t> unmatched;
    for (size_t i = 1; i < 256; ++i) {
        if (!needed[i]) continue;
        size_t match = 1;
        while (match < 256 && !same_look(match, i)) ++match;
        if (match == 256) unmatched.push_back(i);
        else map[i] = static_cast<uint8_t>(match), taken[match] = true;
    }
    size_t free_slot = 255;
    for (const size_t i : unmatched) {
        while (free_slot > 0 && taken[free_slot]) --free_slot;
        if (free_slot == 0) {
            map[i] = nearest_color(out.palette, other.palette[i]);
            continue;
        }
        out.palette[free_slot] = other.palette[i];
        materials[free_slot] = (*other.materials)[i];
        map[i] = static_cast<uint8_t>(free_slot);
        taken[free_slot] = true;
    }

    out.materials = std::make_shared<Materials>(std::move(materials));

    const int first_model = static_cast<int>(out.models.size());
    for (const ModelPtr& m : other.models) {
        VoxelModel copy = *m;
        for (uint8_t& c : copy.cells()) c = map[c];
        out.models.push_back(std::make_shared<VoxelModel>(std::move(copy)));
    }
    const int first_node = next_node_id(out);
    const auto shows = [](const Layer* layer) { return layer && !is_hidden(layer->attributes); };
    const auto open_layer = std::find_if(out.layers.begin(), out.layers.end(), [&](const Layer& l) { return shows(&l); });
    for (const auto& [id, node] : other.nodes) {
        SceneNode copy = node;
        if (auto* t = std::get_if<TransformNode>(&copy)) {
            t->child += first_node;
            // Layers are not brought along, so what they hid is hidden itself.
            if (const Layer* layer = find_layer(other, t->layer); layer && is_hidden(layer->attributes)) t->attributes["_hidden"] = "1";
            if (!shows(find_layer(doc, t->layer)) && open_layer != out.layers.end()) t->layer = open_layer->id;
        }
        if (auto* g = std::get_if<GroupNode>(&copy))
            for (int& c : g->children) c += first_node;
        if (auto* s = std::get_if<ShapeNode>(&copy))
            for (ModelKey& k : s->keys) k.model += first_model;
        out.nodes[id + first_node] = std::move(copy);
    }
    std::get<GroupNode>(out.nodes.at(transform_node(out, kRootNode).child)).children.push_back(kRootNode + first_node);
    return with_name(out, kRootNode + first_node, name);
}

}  // namespace vxl
