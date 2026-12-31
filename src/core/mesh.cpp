#include "mesh.hpp"

#include <map>
#include <span>
#include <unordered_map>

#include "scene.hpp"

namespace vxl {
namespace {

Quad make_quad(int axis, bool positive, int plane, int u0, int v0, int w, int h, uint8_t color) {
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    const auto corner = [&](int cu, int cv) {
        Vec3i p;
        p[axis] = plane;
        p[u] = cu;
        p[v] = cv;
        return p;
    };
    Quad q;
    q.corners = {corner(u0, v0), corner(u0 + w, v0), corner(u0 + w, v0 + h), corner(u0, v0 + h)};
    if (!positive) std::swap(q.corners[1], q.corners[3]);
    q.normal = unit_axis(axis) * (positive ? 1 : -1);
    q.color = color;
    return q;
}

// Covers the cells with the largest rectangles of one color it finds going row by row, and clears them.
template <typename F>
void take_rectangles(std::span<uint8_t> mask, int nu, int nv, const F& found) {
    const auto at = [&](int i, int j) -> uint8_t& { return mask[static_cast<size_t>(i) + static_cast<size_t>(j) * static_cast<size_t>(nu)]; };
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const uint8_t color = at(i, j);
            if (color == 0) continue;
            int w = 1, h = 1;
            while (i + w < nu && at(i + w, j) == color) ++w;
            const auto row_matches = [&](int row) {
                for (int x = i; x < i + w; ++x)
                    if (at(x, row) != color) return false;
                return true;
            };
            while (j + h < nv && row_matches(j + h)) ++h;
            for (int y = j; y < j + h; ++y)
                for (int x = i; x < i + w; ++x) at(x, y) = 0;
            found(i, j, w, h, color);
        }
}

// Faces of voxels, merged into rectangles where `pick(color, color of the neighbor)` gives the same number. 0 leaves a face out.
template <typename F>
std::vector<Quad> faces_where(const BrickMap& map, const F& pick) {
    std::vector<Quad> out;
    size_t entry = 0;
    for_each_cell(map.bricks, [&](Vec3i b) {
        if (!(map.index[entry++] & kBrickOccupied)) return;
        const Vec3i low = b * kBrickSize;
        for (int axis = 0; axis < 3; ++axis)
            for (const bool positive : {false, true})
                for (int k = 0; k < kBrickSize; ++k) {
                    std::array<uint8_t, 64> mask{};
                    for (size_t i = 0; i < 64; ++i) {
                        Vec3i p = low;
                        p[axis] += k;
                        p[(axis + 1) % 3] += static_cast<int>(i % 8);
                        p[(axis + 2) % 3] += static_cast<int>(i / 8);
                        if (const uint8_t color = color_at(map, p)) mask[i] = pick(color, color_at(map, p + unit_axis(axis) * (positive ? 1 : -1)));
                    }
                    take_rectangles(mask, 8, 8, [&](int i, int j, int w, int h, uint8_t color) {
                        Quad q = make_quad(axis, positive, k + (positive ? 1 : 0), i, j, w, h, color);
                        for (Vec3i& c : q.corners) c = c + low + map.origin;
                        out.push_back(q);
                    });
                }
    });
    return out;
}

class VertexTable {
public:
    size_t id(Vec3i p) {
        const auto [it, added] = ids_.try_emplace(p, points_.size() + 1);
        if (added) points_.push_back(p);
        return it->second;
    }
    const std::vector<Vec3i>& points() const { return points_; }

private:
    struct Hash {
        size_t operator()(Vec3i p) const {
            uint64_t h = 0;
            for (int a = 0; a < 3; ++a) h = (h ^ static_cast<uint32_t>(p[a])) * 0x9e3779b97f4a7c15u;
            return static_cast<size_t>(h ^ h >> 32);
        }
    };
    std::unordered_map<Vec3i, size_t, Hash> ids_;
    std::vector<Vec3i> points_;
};

std::string y_up(Vec3i p) { return std::to_string(p.x) + " " + std::to_string(p.z) + " " + std::to_string(-p.y); }

}  // namespace

std::vector<Quad> greedy_mesh(const VoxelModel& model) {
    std::vector<Quad> quads;
    const Vec3i size = model.size();
    const std::vector<PlacedBlock> blocks = blocks_of(model);
    for (int axis = 0; axis < 3; ++axis) {
        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
        std::vector<std::vector<PlacedBlock>> layers(static_cast<size_t>(model.blocks()[axis]));
        for (const PlacedBlock& b : blocks) layers[static_cast<size_t>(b.at[axis])].push_back(b);
        for (const bool positive : {false, true}) {
            const Vec3i outward = unit_axis(axis) * (positive ? 1 : -1);
            for (int k = 0; k < size[axis]; ++k) {
                const std::vector<PlacedBlock>& layer = layers[static_cast<size_t>(k / kBlockSize)];
                if (layer.empty()) continue;
                Box around = block_box(layer.front().at);
                for (const PlacedBlock& b : layer) around = joined(around, block_box(b.at));
                const int low_u = around.lo[u], low_v = around.lo[v], nu = around.size()[u], nv = around.size()[v];
                std::vector<uint8_t> mask(static_cast<size_t>(nu) * static_cast<size_t>(nv));
                for (const PlacedBlock& b : layer) {
                    const Vec3i low = b.at * kBlockSize;
                    for (int j = 0; j < kBlockSize; ++j)
                        for (int i = 0; i < kBlockSize; ++i) {
                            Vec3i p = low;
                            p[axis] = k;
                            p[u] += i;
                            p[v] += j;
                            const uint8_t color = (*b.cells)[cell_in_block(p)];
                            if (color != 0 && model.get(p + outward) == 0) mask[static_cast<size_t>(p[u] - low_u) + static_cast<size_t>(p[v] - low_v) * static_cast<size_t>(nu)] = color;
                        }
                }
                take_rectangles(mask, nu, nv, [&](int i, int j, int w, int h, uint8_t color) { quads.push_back(make_quad(axis, positive, k + (positive ? 1 : 0), low_u + i, low_v + j, w, h, color)); });
            }
        }
    }
    return quads;
}

std::vector<Quad> scene_mesh(const Document& doc, int frame) {
    std::vector<Quad> out;
    std::map<int, std::vector<Quad>> meshes;
    for (const Instance& i : flatten(doc, frame)) {
        if (!i.visible) continue;
        const VoxelModel& model = *doc.models[static_cast<size_t>(i.model)];
        const auto [it, added] = meshes.try_emplace(i.model);
        if (added) it->second = greedy_mesh(model);
        const Rotation& r = i.transform.rotation;
        const bool mirrored = dot(cross(r.rows[0], r.rows[1]), r.rows[2]) < 0;
        for (Quad q : it->second) {
            for (Vec3i& c : q.corners) c = r * (c - model.size() / 2) + i.transform.translation;
            if (mirrored) std::swap(q.corners[1], q.corners[3]);
            q.normal = r * q.normal;
            out.push_back(q);
        }
    }
    return out;
}

SceneFaces faces_of(const BrickMap& map, const std::array<Body, 256>& bodies) {
    const auto open = [&](uint8_t color, uint8_t next) { return next == 0 || (bodies[next] == Body::Clear && bodies[color] != Body::Clear); };
    const auto touching = [&](uint8_t color, uint8_t next) {
        return next != color && (bodies[color] == Body::Cloudy || (bodies[color] == Body::Clear && bodies[next] == Body::Clear));
    };
    return {faces_where(map, [&](uint8_t color, uint8_t next) { return open(color, next) ? color : uint8_t{0}; }),
            faces_where(map, [&](uint8_t color, uint8_t next) { return !open(color, next) && touching(color, next) ? color : uint8_t{0}; })};
}

std::vector<Quad> outline(const BrickMap& map, const std::array<bool, 256>& inside) {
    return faces_where(map, [&](uint8_t color, uint8_t next) { return static_cast<uint8_t>(inside[color] && !inside[next] ? 1 : 0); });
}

std::string obj_text(const std::vector<Quad>& quads, const std::string& material_file) {
    VertexTable vertices;
    VertexTable normals;
    std::string faces;
    for (const Quad& q : quads) {
        const size_t n = normals.id(q.normal);
        faces += "f";
        for (const Vec3i c : q.corners) faces += " " + std::to_string(vertices.id(c)) + "/" + std::to_string(q.color) + "/" + std::to_string(n);
        faces += "\n";
    }
    std::string out = "mtllib " + material_file + "\nusemtl palette\n";
    for (const Vec3i p : vertices.points()) out += "v " + y_up(p) + "\n";
    for (int i = 1; i < 256; ++i) out += "vt " + std::to_string((static_cast<double>(i) - 0.5) / 256.0) + " 0.5\n";
    for (const Vec3i n : normals.points()) out += "vn " + y_up(n) + "\n";
    return out + faces;
}

std::string mtl_text(const std::string& palette_image) {
    return "newmtl palette\nKd 1 1 1\nKs 0 0 0\nillum 1\nmap_Kd " + palette_image + "\n";
}

std::string ply_text(const std::vector<Quad>& quads, const Palette& palette) {
    std::string out = "ply\nformat ascii 1.0\nelement vertex " + std::to_string(quads.size() * 4) +
                      "\nproperty float x\nproperty float y\nproperty float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nelement face " +
                      std::to_string(quads.size()) + "\nproperty list uchar int vertex_indices\nend_header\n";
    for (const Quad& q : quads) {
        const Rgba c = palette[q.color];
        const std::string color = " " + std::to_string(c.r) + " " + std::to_string(c.g) + " " + std::to_string(c.b) + "\n";
        for (const Vec3i p : q.corners) out += y_up(p) + color;
    }
    for (size_t i = 0; i < quads.size(); ++i) {
        out += "4";
        for (size_t k = 0; k < 4; ++k) out += " " + std::to_string(i * 4 + k);
        out += "\n";
    }
    return out;
}

}  // namespace vxl
