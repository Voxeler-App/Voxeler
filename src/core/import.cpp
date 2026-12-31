#include "import.hpp"

#include <cmath>
#include <map>

#include "edit_ops.hpp"
#include "format/byte_reader.hpp"
#include "readers.hpp"
#include "scene.hpp"

namespace vxl {
namespace {

constexpr int kMaxExtent = kMaxModelSize;

void add_voxel(std::vector<ColoredVoxel>& out, const ColoredVoxel& v) {
    if (out.size() >= kMaxVoxels) throw ImportError("more than " + std::to_string(kMaxVoxels) + " voxels");
    out.push_back(v);
}

struct CloudPoint {
    std::array<double, 3> position{};
    Rgba color{200, 200, 200, 255};
};

// `each_point` calls what it is given for every point of the file. It does so twice, since keeping them would take more memory than the voxels.
template <typename F>
std::vector<ColoredVoxel> voxels_from_points(const F& each_point, int longest_side, bool y_is_up) {
    const auto place_of = [&](const CloudPoint& p) { return y_is_up ? std::array{p.position[0], -p.position[2], p.position[1]} : p.position; };
    std::array<double, 3> low{1e300, 1e300, 1e300}, high{-1e300, -1e300, -1e300};
    size_t count = 0;
    each_point([&](const CloudPoint& p) {
        if (++count > kMaxVoxels) throw ImportError("too many points");
        const std::array<double, 3> place = place_of(p);
        for (size_t a = 0; a < 3; ++a) {
            if (!(std::abs(place[a]) <= 1e300)) throw ImportError("a point has an invalid position");
            low[a] = std::min(low[a], place[a]);
            high[a] = std::max(high[a], place[a]);
        }
    });
    if (count == 0) throw ImportError("the file has no points");
    const double extent = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
    const double scale = longest_side > 0 && extent > 0.0 ? (static_cast<double>(longest_side) - 0.001) / extent : 1.0;
    if (extent * scale > kMaxExtent) throw ImportError("the points span " + std::to_string(static_cast<int64_t>(std::min(extent, 1e15))) + " voxels. Import them at a smaller size.");
    std::vector<ColoredVoxel> out;
    out.reserve(count);
    each_point([&](const CloudPoint& p) {
        const std::array<double, 3> place = place_of(p);
        const auto cell = [&](size_t a) { return static_cast<int>(longest_side > 0 ? std::floor((place[a] - low[a]) * scale) : std::floor(place[a]) - std::floor(low[a])); };
        out.push_back({{cell(0), cell(1), cell(2)}, p.color});
    });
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

double read_number(ByteReader<ImportError>& in, PlyType type) {
    switch (type) {
        case PlyType::Int8: return in.number<int8_t>("point");
        case PlyType::UInt8: return in.number<uint8_t>("point");
        case PlyType::Int16: return in.number<int16_t>("point");
        case PlyType::UInt16: return in.number<uint16_t>("point");
        case PlyType::Int32: return in.number<int32_t>("point");
        case PlyType::UInt32: return in.number<uint32_t>("point");
        case PlyType::Float: return static_cast<double>(in.number<float>("point"));
        case PlyType::Double: return in.number<double>("point");
    }
    throw ImportError("unknown PLY type");
}

}  // namespace

std::vector<ColoredVoxel> read_qubicle(std::span<const std::byte> bytes) {
    constexpr uint32_t kRepeat = 2, kNextSlice = 6;
    ByteReader<ImportError> in(bytes);
    if (in.number<uint32_t>("header") != 257u) throw ImportError("not a Qubicle Binary 1.1 file");
    const auto flag = [&] { return in.number<uint32_t>("header") == 1u; };
    const bool blue_first = flag(), right_handed = flag(), compressed = flag();
    in.number<uint32_t>("header");
    const auto matrices = in.number<uint32_t>("header");
    std::vector<ColoredVoxel> out;
    for (uint32_t m = 0; m < matrices; ++m) {
        in.take(in.number<uint8_t>("name"), "name");
        std::array<int, 3> size{}, position{};
        for (int& s : size) {
            s = in.number<int32_t>("matrix size");
            if (s < 0 || s > kMaxExtent) throw ImportError("matrix size out of range: " + std::to_string(s));
        }
        for (int& p : position) {
            p = in.number<int32_t>("matrix position");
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
                if (static_cast<size_t>(slice) > in.remaining() / 4) throw ImportError("truncated matrix");
                for (; index < slice; ++index) add(index, z, in.number<uint32_t>("matrix"));
                continue;
            }
            for (uint32_t code = in.number<uint32_t>("matrix"); code != kNextSlice; code = in.number<uint32_t>("matrix")) {
                if (code != kRepeat) {
                    add(index++, z, code);
                    continue;
                }
                const uint32_t count = in.number<uint32_t>("matrix"), color = in.number<uint32_t>("matrix");
                if (count > slice - index) throw ImportError("a matrix has too many voxels");
                for (uint32_t i = 0; i < count; ++i) add(index++, z, color);
            }
        }
    }
    return out;
}

std::vector<ColoredVoxel> read_xyz(const std::string& text, int longest_side, bool y_is_up) {
    const auto each_point = [&](const auto& found_one) {
        Lines in(text);
        while (in.next()) {
            if (in.at_end() || in.take('#')) continue;
            std::array<double, 6> v{};
            size_t found = 0;
            for (; found < v.size(); ++found) {
                while (!in.at_end() && (in.take(',') || in.take(';'))) {}
                const auto n = in.number();
                if (!n) break;
                v[found] = *n;
            }
            if (found < 3) in.fail("not a point");
            CloudPoint p{{v[0], v[1], v[2]}};
            if (found == 6) p.color = {channel_of(v[3]), channel_of(v[4]), channel_of(v[5]), 255};
            found_one(p);
        }
    };
    return voxels_from_points(each_point, longest_side, y_is_up);
}

std::vector<ColoredVoxel> read_ply(std::span<const std::byte> bytes, int longest_side, bool y_is_up) {
    ByteReader<ImportError> in(bytes);
    const auto next_line = [&] {
        std::string line;
        for (char c = in.number<char>("header"); c != '\n'; c = in.number<char>("header")) {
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
    std::string text;
    if (!binary) text = in.text(static_cast<int64_t>(in.remaining()), "points");
    const auto each_point = [&](const auto& found_one) {
        ByteReader<ImportError> numbers = in;
        const char* at = text.c_str();
        for (uint64_t i = 0; i < count; ++i) {
            CloudPoint p;
            for (const Property& property : properties) {
                const std::optional<double> number = binary ? read_number(numbers, property.type) : next_number(at);
                if (!number) throw ImportError("truncated points");
                const double v = *number;
                const bool unit_range = property.type == PlyType::Float || property.type == PlyType::Double;
                const auto shade = [&] { return channel_of(unit_range ? v * 255.0 : v); };
                switch (property.role) {
                    case 0: case 1: case 2: p.position[static_cast<size_t>(property.role)] = v; break;
                    case 3: case 6: p.color.r = shade(); break;
                    case 4: case 7: p.color.g = shade(); break;
                    case 5: case 8: p.color.b = shade(); break;
                    default: break;
                }
            }
            found_one(p);
        }
    };
    return voxels_from_points(each_point, longest_side, y_is_up);
}

std::vector<ColoredVoxel> voxels_from_heights(const Image& heights, int max_height) {
    if (heights.width > kMaxExtent || heights.height > kMaxExtent) throw ImportError("the image is larger than " + std::to_string(kMaxExtent) + " pixels");
    if (max_height < 1 || max_height > kMaxExtent) throw InvalidArgument("height out of range: " + std::to_string(max_height));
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
    VoxelModel model(extent);
    CellWriter write(model);
    for (size_t i = 0; i < voxels.size(); ++i) write.set(voxels[i].cell - low, q.indices[i]);
    Document doc = remove_nodes(new_document({1, 1, 1}), std::vector<int>{2});
    doc.models.clear();
    doc.palette = q.palette;
    return add_instance(doc, std::move(model), {0, 0, extent.z / 2}).doc;
}

}  // namespace vxl
