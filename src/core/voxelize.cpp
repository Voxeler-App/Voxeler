#include "voxelize.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <sstream>

#include "mesh.hpp"
#include "parallel.hpp"

namespace vxl {
namespace {

using Point = std::array<double, 3>;

constexpr size_t kMaxPoints = size_t{1} << 25, kMaxSamples = size_t{1} << 26;
constexpr size_t kMaxCorners = 4096;  // of one face

// Text of a file, one line at a time.
class Lines {
public:
    explicit Lines(const std::string& text) : in_(text) {}
    bool next() {
        if (!std::getline(in_, line_)) return false;
        ++number_;
        while (!line_.empty() && line_.back() == '\\') {
            line_.back() = ' ';
            std::string more;
            if (!std::getline(in_, more)) break;
            ++number_;
            line_ += more;
        }
        while (!line_.empty() && std::isspace(static_cast<unsigned char>(line_.back()))) line_.pop_back();
        at_ = line_.c_str();
        return true;
    }
    std::string word() {
        skip_spaces();
        const char* start = at_;
        while (*at_ && !std::isspace(static_cast<unsigned char>(*at_))) ++at_;
        return {start, at_};
    }
    std::string rest() {
        skip_spaces();
        return at_;
    }
    std::optional<double> number() {
        char* end = nullptr;
        const double v = std::strtod(at_, &end);
        if (end == at_) return std::nullopt;
        at_ = end;
        return v;
    }
    std::optional<long> whole() {
        char* end = nullptr;
        const long v = std::strtol(at_, &end, 10);
        if (end == at_) return std::nullopt;
        at_ = end;
        return v;
    }
    bool take(char c) {
        if (*at_ != c) return false;
        ++at_;
        return true;
    }
    bool at_end() {
        skip_spaces();
        return *at_ == '\0';
    }
    [[noreturn]] void fail(const std::string& what) const { throw ImportError("line " + std::to_string(number_) + ": " + what); }

private:
    void skip_spaces() {
        while (std::isspace(static_cast<unsigned char>(*at_))) ++at_;
    }
    std::istringstream in_;
    std::string line_;
    const char* at_ = nullptr;
    int number_ = 0;
};

bool is_option_value(const std::string& word) {
    char* end = nullptr;
    std::strtod(word.c_str(), &end);
    return word == "on" || word == "off" || (!word.empty() && *end == '\0');
}

uint8_t channel(double v) { return static_cast<uint8_t>(std::lround(std::clamp(std::isfinite(v) ? v : 0.0, 0.0, 1.0) * 255.0)); }

int surface_named(ColoredMesh& mesh, std::map<std::string, int>& known, const std::string& name) {
    const auto [it, added] = known.try_emplace(name, static_cast<int>(mesh.surfaces.size()));
    if (added) mesh.surfaces.push_back({name, {200, 200, 200, 255}, {}});
    return it->second;
}

struct Corner {
    int point = 0, place = -1;
};

using Flat = std::array<double, 2>;
double turn(Flat a, Flat b, Flat c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); }

// Cuts ears off a face, so that hollow corners stay hollow.
void add_face(ColoredMesh& mesh, std::vector<Corner> face, int surface) {
    const auto add = [&](const Corner& a, const Corner& b, const Corner& c) { mesh.triangles.push_back({{a.point, b.point, c.point}, {a.place, b.place, c.place}, surface}); };
    const auto at = [&](const Corner& c) { return mesh.points[static_cast<size_t>(c.point)]; };
    if (face.size() == 3) return add(face[0], face[1], face[2]);
    Point normal{};
    for (size_t i = 0; i < face.size(); ++i) {
        const Vec3f a = at(face[i]), b = at(face[(i + 1) % face.size()]);
        for (int k = 0; k < 3; ++k) {
            const int u = (k + 1) % 3, v = (k + 2) % 3;
            normal[static_cast<size_t>(k)] += (static_cast<double>(a[u]) - static_cast<double>(b[u])) * (static_cast<double>(a[v]) + static_cast<double>(b[v]));
        }
    }
    const auto larger = [](double a, double b) { return std::abs(a) < std::abs(b); };
    const auto axis = static_cast<int>(std::max_element(normal.begin(), normal.end(), larger) - normal.begin());
    const double way = normal[static_cast<size_t>(axis)] < 0.0 ? -1.0 : 1.0;
    std::vector<Flat> flat;
    for (const Corner& c : face) flat.push_back({static_cast<double>(at(c)[(axis + 1) % 3]), static_cast<double>(at(c)[(axis + 2) % 3])});
    const auto is_ear = [&](size_t i) {
        const size_t n = face.size(), before = (i + n - 1) % n, after = (i + 1) % n;
        if (turn(flat[before], flat[i], flat[after]) * way <= 0.0) return false;
        for (size_t k = 0; k < n; ++k) {
            if (k == before || k == i || k == after || flat[k] == flat[before] || flat[k] == flat[i] || flat[k] == flat[after]) continue;
            if (turn(flat[before], flat[i], flat[k]) * way >= 0.0 && turn(flat[i], flat[after], flat[k]) * way >= 0.0 && turn(flat[after], flat[before], flat[k]) * way >= 0.0) return false;
        }
        return true;
    };
    while (face.size() > 3) {
        size_t ear = 0;
        while (ear < face.size() && !is_ear(ear)) ++ear;
        // A face that crosses itself has none left.
        if (ear == face.size()) ear = 0;
        const size_t n = face.size();
        add(face[(ear + n - 1) % n], face[ear], face[(ear + 1) % n]);
        face.erase(face.begin() + static_cast<std::ptrdiff_t>(ear));
        flat.erase(flat.begin() + static_cast<std::ptrdiff_t>(ear));
    }
    add(face[0], face[1], face[2]);
}

// The picture, and the same at half the size, down to one pixel.
std::vector<Image> shrunk_copies(const Image& picture) {
    std::vector<Image> out{picture};
    while (out.back().width > 1 || out.back().height > 1) {
        const Image& from = out.back();
        Image half{std::max(from.width / 2, 1), std::max(from.height / 2, 1), {}};
        half.pixels.reserve(static_cast<size_t>(half.width) * static_cast<size_t>(half.height));
        for (int y = 0; y < half.height; ++y)
            for (int x = 0; x < half.width; ++x) {
                std::array<int, 4> sum{};
                for (const auto& [dx, dy] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}}) {
                    const Rgba c = from.at(std::min(2 * x + dx, from.width - 1), std::min(2 * y + dy, from.height - 1));
                    sum[0] += c.r * c.a, sum[1] += c.g * c.a, sum[2] += c.b * c.a, sum[3] += c.a;
                }
                const auto mean = [&](size_t i) { return static_cast<uint8_t>(sum[3] == 0 ? 0 : (sum[i] + sum[3] / 2) / sum[3]); };
                half.pixels.push_back({mean(0), mean(1), mean(2), static_cast<uint8_t>((sum[3] + 2) / 4)});
            }
        out.push_back(std::move(half));
    }
    return out;
}

Rgba picture_at(const Image& picture, double u, double v) {
    const auto pixel = [](double place, int size) { return std::clamp(static_cast<int>((place - std::floor(place)) * size), 0, size - 1); };
    // Places count from the bottom.
    return picture.at(pixel(u, picture.width), picture.height - 1 - pixel(v, picture.height));
}

// A cell and a color in one number, so that sorting brings the same cells together.
uint64_t sample_of(const std::array<int, 3>& cell, Rgba c) {
    static_assert(kMaxMeshSide <= 1 << 12);
    const auto part = [](int v) { return static_cast<uint64_t>(v); };
    return part(cell[2]) << 48 | part(cell[1]) << 36 | part(cell[0]) << 24 | part(c.r) << 16 | part(c.g) << 8 | part(c.b);
}
ColoredVoxel voxel_of(uint64_t sample) {
    const auto part = [&](int shift, uint64_t mask) { return static_cast<int>(sample >> shift & mask); };
    return {{part(24, 0xfff), part(36, 0xfff), part(48, 0xfff)}, {static_cast<uint8_t>(part(16, 0xff)), static_cast<uint8_t>(part(8, 0xff)), static_cast<uint8_t>(part(0, 0xff)), 255}};
}

struct Voxelizer {
    const ColoredMesh& mesh;
    std::vector<const std::vector<Image>*> pictures;  // by surface
    Point low;
    double scale;
    std::array<int, 3> size;

    // Marks a cell wherever a line through the middle of cells, along any axis, meets the triangle.
    void add(const ColoredMesh::Triangle& t, std::vector<uint64_t>& out) const {
        std::array<Point, 3> p;
        for (size_t i = 0; i < 3; ++i)
            for (int a = 0; a < 3; ++a) p[i][static_cast<size_t>(a)] = (static_cast<double>(mesh.points[static_cast<size_t>(t.points[i])][a]) - low[static_cast<size_t>(a)]) * scale;
        const Point e = difference(p[1], p[0]), f = difference(p[2], p[0]);
        const Point normal{e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
        const Image* picture = picture_for(t, std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]));
        for (size_t axis = 0; axis < 3; ++axis) {
            const size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
            if (std::abs(normal[axis]) < 1e-12) continue;
            const auto [v0, v1] = std::minmax({p[0][v], p[1][v], p[2][v]});
            const auto [d0, d1] = std::minmax({p[0][axis], p[1][axis], p[2][axis]});
            for (int j = first_cell(v0); j <= std::min(last_cell(v1), size[v] - 1); ++j) {
                const double y = j + 0.5;
                double u0 = 1e30, u1 = -1e30;
                for (size_t i = 0; i < 3; ++i) {
                    const Point &a = p[i], &b = p[(i + 1) % 3];
                    if (a[v] == b[v] || y < std::min(a[v], b[v]) - kSlack || y > std::max(a[v], b[v]) + kSlack) continue;
                    const double x = a[u] + (b[u] - a[u]) * std::clamp((y - a[v]) / (b[v] - a[v]), 0.0, 1.0);
                    u0 = std::min(u0, x), u1 = std::max(u1, x);
                }
                for (int i = first_cell(u0); i <= std::min(last_cell(u1), size[u] - 1); ++i) {
                    const double x = i + 0.5;
                    const double depth = std::clamp(p[0][axis] - (normal[u] * (x - p[0][u]) + normal[v] * (y - p[0][v])) / normal[axis], d0, d1);
                    // Between two cells it belongs to the one behind it.
                    std::array<int, 3> cell{};
                    cell[axis] = std::clamp(static_cast<int>(std::floor(depth - std::copysign(1e-3, normal[axis]))), 0, size[axis] - 1);
                    cell[u] = i, cell[v] = j;
                    const double second = ((x - p[0][u]) * f[v] - (y - p[0][v]) * f[u]) / normal[axis], third = (e[u] * (y - p[0][v]) - e[v] * (x - p[0][u])) / normal[axis];
                    if (const Rgba c = color_at(t, picture, std::clamp(second, 0.0, 1.0), std::clamp(third, 0.0, 1.0)); c.a >= 128) out.push_back(sample_of(cell, c));
                }
            }
        }
    }

private:
    static constexpr double kSlack = 1e-6;  // so that no line slips through between two triangles
    static Point difference(const Point& a, const Point& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
    static int first_cell(double v) { return static_cast<int>(std::max(std::ceil(std::min(v, 1e6) - 0.5 - kSlack), 0.0)); }
    static int last_cell(double v) { return static_cast<int>(std::floor(std::clamp(v, -1.0, 1e6) - 0.5 + kSlack)); }

    // The copy whose pixels are about as large as voxels.
    const Image* picture_for(const ColoredMesh::Triangle& t, double cells) const {
        const std::vector<Image>* copies = pictures[static_cast<size_t>(t.surface)];
        if (!copies || std::min({t.places[0], t.places[1], t.places[2]}) < 0) return nullptr;
        const auto place = [&](size_t i) { return mesh.places[static_cast<size_t>(t.places[i])]; };
        const auto span = [&](size_t i, size_t a) { return static_cast<double>(place(i)[a]) - static_cast<double>(place(0)[a]); };
        const double pixels = std::abs(span(1, 0) * span(2, 1) - span(1, 1) * span(2, 0)) * copies->front().width * copies->front().height;
        const double halvings = 0.5 * std::log2(std::max(pixels / std::max(cells, 1e-9), 1.0));
        return &(*copies)[std::min(static_cast<size_t>(std::min(halvings, 32.0)), copies->size() - 1)];
    }

    Rgba color_at(const ColoredMesh::Triangle& t, const Image* picture, double second, double third) const {
        const double first = std::max(1.0 - second - third, 0.0);
        if (picture) {
            const auto place = [&](size_t a) {
                const auto of = [&](size_t i) { return static_cast<double>(mesh.places[static_cast<size_t>(t.places[i])][a]); };
                return of(0) * first + of(1) * second + of(2) * third;
            };
            return picture_at(*picture, place(0), place(1));
        }
        if (mesh.point_colors.empty()) return mesh.surfaces[static_cast<size_t>(t.surface)].color;
        const auto mixed = [&](uint8_t Rgba::*c) {
            const auto of = [&](size_t i) { return static_cast<double>(mesh.point_colors[static_cast<size_t>(t.points[i])].*c); };
            return static_cast<uint8_t>(std::lround(std::clamp(of(0) * first + of(1) * second + of(2) * third, 0.0, 255.0)));
        };
        return {mixed(&Rgba::r), mixed(&Rgba::g), mixed(&Rgba::b), 255};
    }
};

struct Extent {
    Point low{1e30, 1e30, 1e30}, high{-1e30, -1e30, -1e30};
    double longest = 0.0;
};

Extent extent_of(const ColoredMesh& mesh) {
    Extent e;
    for (const ColoredMesh::Triangle& t : mesh.triangles)
        for (const int i : t.points)
            for (size_t a = 0; a < 3; ++a) {
                const double at = static_cast<double>(mesh.points[static_cast<size_t>(i)][static_cast<int>(a)]);
                e.low[a] = std::min(e.low[a], at), e.high[a] = std::max(e.high[a], at);
            }
    e.longest = std::max({e.high[0] - e.low[0], e.high[1] - e.low[1], e.high[2] - e.low[2]});
    if (!(e.longest > 0.0)) throw ImportError("the mesh has no extent");
    return e;
}

}  // namespace

ColoredMesh read_obj(const std::string& text, bool y_is_up) {
    ColoredMesh mesh;
    std::map<std::string, int> known;
    int surface = surface_named(mesh, known, "");
    Lines in(text);
    const auto resolved = [&](long index, size_t count) {
        const long at = index > 0 ? index - 1 : static_cast<long>(count) + index;
        if (index == 0 || at < 0 || at >= static_cast<long>(count)) in.fail("a face uses something that is not there");
        return static_cast<int>(at);
    };
    while (in.next()) {
        const std::string what = in.word();
        if (what == "v") {
            std::array<double, 6> v{};
            size_t found = 0;
            while (found < v.size()) {
                const auto n = in.number();
                if (!n) break;
                v[found++] = *n;
            }
            if (found < 3 || !std::all_of(v.begin(), v.begin() + 3, [](double x) { return std::abs(x) < 1e15; })) in.fail("not a point");
            if (mesh.points.size() == kMaxPoints) in.fail("too many points");
            mesh.points.push_back(y_is_up ? Vec3f{static_cast<float>(v[0]), static_cast<float>(-v[2]), static_cast<float>(v[1])} : Vec3f{static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])});
            if (found == 6 || !mesh.point_colors.empty()) {
                mesh.point_colors.resize(mesh.points.size(), {200, 200, 200, 255});
                if (found == 6) mesh.point_colors.back() = {channel(v[3]), channel(v[4]), channel(v[5]), 255};
            }
        } else if (what == "vt") {
            const auto u = in.number(), v = in.number();
            if (!u || !std::isfinite(*u) || (v && !std::isfinite(*v))) in.fail("not a place on a picture");
            if (mesh.places.size() == kMaxPoints) in.fail("too many places on pictures");
            mesh.places.push_back({static_cast<float>(*u), static_cast<float>(v.value_or(0.0))});
        } else if (what == "f") {
            std::vector<Corner> face;
            while (!in.at_end()) {
                const auto point = in.whole();
                if (!point || face.size() == kMaxCorners) in.fail("not a face");
                Corner c{resolved(*point, mesh.points.size()), -1};
                if (in.take('/')) {
                    if (const auto place = in.whole()) c.place = resolved(*place, mesh.places.size());
                    if (in.take('/')) in.whole();
                }
                face.push_back(c);
            }
            if (face.size() < 3) in.fail("not a face");
            if (mesh.triangles.size() + face.size() > kMaxPoints) in.fail("too many faces");
            add_face(mesh, std::move(face), surface);
        } else if (what == "usemtl") {
            surface = surface_named(mesh, known, in.rest());
        } else if (what == "mtllib") {
            mesh.libraries.push_back(in.rest());
        }
    }
    if (mesh.triangles.empty()) throw ImportError("the file has no faces");
    if (!mesh.point_colors.empty()) mesh.point_colors.resize(mesh.points.size(), {200, 200, 200, 255});
    return mesh;
}

ColoredMesh with_library(ColoredMesh mesh, const std::string& text) {
    MeshSurface* current = nullptr;
    Lines in(text);
    while (in.next()) {
        const std::string what = in.word();
        if (what == "newmtl") {
            const std::string name = in.rest();
            const auto it = std::find_if(mesh.surfaces.begin(), mesh.surfaces.end(), [&](const MeshSurface& s) { return s.name == name; });
            current = it == mesh.surfaces.end() ? nullptr : &*it;
        } else if (what == "Kd" && current) {
            const auto r = in.number(), g = in.number(), b = in.number();
            if (r) current->color = {channel(*r), channel(g.value_or(*r)), channel(b.value_or(*r)), 255};
        } else if (what == "map_Kd" && current) {
            // Options such as "-s 1 1 1" come before the name, which may have spaces.
            std::string name = in.rest();
            for (bool option = false; name.starts_with('-') || (option && is_option_value(name.substr(0, name.find(' ')))); name = in.rest()) option = true, in.word();
            current->picture = name;
        }
    }
    return mesh;
}

int usual_mesh_size(const std::string& text) {
    constexpr double kTiny = 8.0, kHuge = 1024.0;
    const double units = extent_of(read_obj(text, true)).longest;
    if (!text.starts_with(kVoxelUnits) && (units < kTiny || units > kHuge)) return 128;
    return static_cast<int>(std::clamp(std::round(units), 1.0, static_cast<double>(kMaxMeshSide)));
}

std::vector<ColoredVoxel> voxels_from_mesh(const ColoredMesh& mesh, const std::map<std::string, Image>& pictures, int longest_side) {
    if (longest_side < 1 || longest_side > kMaxMeshSide) throw InvalidArgument("the longest side must be 1 to " + std::to_string(kMaxMeshSide));
    const auto [low, high, extent] = extent_of(mesh);
    Voxelizer to_voxels{mesh, {}, low, longest_side / extent, {}};
    // A hair over a whole number of voxels is still that number.
    for (size_t a = 0; a < 3; ++a) to_voxels.size[a] = std::clamp(static_cast<int>(std::ceil((high[a] - low[a]) * to_voxels.scale - 1e-3)), 1, longest_side);
    std::map<std::string, std::vector<Image>> copies;
    for (const auto& [name, picture] : pictures)
        if (!picture.pixels.empty()) copies[name] = shrunk_copies(picture);
    for (const MeshSurface& s : mesh.surfaces) {
        const auto it = copies.find(s.picture);
        to_voxels.pictures.push_back(s.picture.empty() || it == copies.end() ? nullptr : &it->second);
    }

    std::vector<uint64_t> samples;
    constexpr size_t kTogether = 256, kParts = 64;
    for (size_t first = 0; first < mesh.triangles.size(); first += kTogether * kParts) {
        std::array<std::vector<uint64_t>, kParts> found;
        parallel_for(static_cast<int>(kParts), [&](int part) {
            const size_t from = first + static_cast<size_t>(part) * kTogether;
            for (size_t i = from; i < std::min(from + kTogether, mesh.triangles.size()); ++i) to_voxels.add(mesh.triangles[i], found[static_cast<size_t>(part)]);
        });
        for (const std::vector<uint64_t>& f : found) samples.insert(samples.end(), f.begin(), f.end());
        if (samples.size() > kMaxSamples) throw ImportError("the mesh has too much surface. Import it at a smaller size");
    }
    std::sort(samples.begin(), samples.end());

    // Of several colors in a cell, the most frequent one.
    std::vector<ColoredVoxel> out;
    for (size_t i = 0; i < samples.size();) {
        size_t best = i, most = 0, at = i;
        while (at < samples.size() && samples[at] >> 24 == samples[i] >> 24) {
            const size_t start = at;
            while (at < samples.size() && samples[at] == samples[start]) ++at;
            if (at - start > most) most = at - start, best = start;
        }
        out.push_back(voxel_of(samples[best]));
        i = at;
    }
    return out;
}

}  // namespace vxl
