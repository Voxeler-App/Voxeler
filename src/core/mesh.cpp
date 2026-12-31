#include "mesh.hpp"

#include <cstdio>
#include <map>
#include <span>
#include <unordered_map>

#include "format/parallel.hpp"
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
    std::unordered_map<Vec3i, size_t, CellHash> ids_;
    std::vector<Vec3i> points_;
};

constexpr size_t kMaxSmoothFaces = size_t{1} << 24;

// The place of every color on the palette picture, from 1.
std::string palette_places() {
    std::string out;
    for (int i = 1; i < 256; ++i) out += "vt " + std::to_string((static_cast<double>(i) - 0.5) / 256.0) + " 0.5\n";
    return out;
}

std::string text_of(Vec3i p) {
    const Vec3i up = y_up(p);
    return std::to_string(up.x) + " " + std::to_string(up.y) + " " + std::to_string(up.z);
}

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
            std::vector<std::vector<Quad>> planes(static_cast<size_t>(size[axis]));
            parallel_for(size[axis], [&](int k) {
                const std::vector<PlacedBlock>& layer = layers[static_cast<size_t>(k / kBlockSize)];
                if (layer.empty()) return;
                Box around = block_box(layer.front().at);
                for (const PlacedBlock& b : layer) around = joined(around, block_box(b.at));
                const int low_u = around.lo[u], low_v = around.lo[v], nu = around.size()[u], nv = around.size()[v];
                std::vector<uint8_t> mask(static_cast<size_t>(nu) * static_cast<size_t>(nv));
                for (const PlacedBlock& b : layer) {
                    Vec3i first = b.at * kBlockSize;
                    first[axis] = k;
                    // The neighbors all lie in one block, this one or the next.
                    const Vec3i beside = first + outward;
                    const Block* next = model.contains(beside) ? model.block(block_of(beside)) : nullptr;
                    const size_t at = cell_in_block(first), at_next = cell_in_block(beside), step_u = cell_in_block(unit_axis(u)), step_v = cell_in_block(unit_axis(v));
                    for (size_t j = 0; j < kBlockSize; ++j) {
                        uint8_t* row = &mask[static_cast<size_t>(first[u] - low_u) + (static_cast<size_t>(first[v] - low_v) + j) * static_cast<size_t>(nu)];
                        for (size_t i = 0; i < kBlockSize; ++i) {
                            const size_t offset = i * step_u + j * step_v;
                            if (!next || (*next)[at_next + offset] == 0) row[i] = (*b.cells)[at + offset];
                        }
                    }
                }
                take_rectangles(mask, nu, nv, [&](int i, int j, int w, int h, uint8_t color) { planes[static_cast<size_t>(k)].push_back(make_quad(axis, positive, k + (positive ? 1 : 0), low_u + i, low_v + j, w, h, color)); });
            });
            for (const std::vector<Quad>& plane : planes) quads.insert(quads.end(), plane.begin(), plane.end());
        }
    }
    return quads;
}

std::vector<Quad> scene_mesh(const Document& doc, int frame) {
    std::vector<Quad> out;
    std::map<int, std::vector<Quad>> meshes;
    for (const Instance& i : flatten(doc, frame)) {
        if (!i.visible) continue;
        const VoxelModel& model = model_at(doc, i.model);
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

SmoothMesh smooth_mesh(const BrickMap& map) {
    constexpr float kFar = 0.9f;
    std::array<Body, 256> bodies{};
    SmoothMesh out;
    VertexTable corners;
    std::vector<std::array<int, 6>> beside;  // the neighbors of a point along the edges, -1 for none
    std::vector<Vec3f> room;                 // how far a point may move
    const auto point = [&](Vec3i p) {
        const int id = static_cast<int>(corners.id(p)) - 1;
        if (static_cast<size_t>(id) == beside.size()) beside.push_back({-1, -1, -1, -1, -1, -1}), room.push_back({kFar, kFar, kFar});
        return id;
    };
    const auto link = [&](int from, int to, Vec3i step) {
        const int axis = step.x != 0 ? 0 : (step.y != 0 ? 1 : 2);
        beside[static_cast<size_t>(from)][static_cast<size_t>(2 * axis + (step[axis] > 0 ? 1 : 0))] = to;
    };
    // Two sides that face each other never meet, whether the body or a gap is between them.
    const auto room_at = [&](Vec3i cell, Vec3i normal) {
        const auto same = [&](Vec3i from, Vec3i step, bool filled) {
            int run = 1;
            while (run < 3 && (color_at(map, from + step * run) != 0) == filled) ++run;
            return run;
        };
        return 0.3f * static_cast<float>(std::min(same(cell, -normal, true), same(cell + normal, normal, false)));
    };
    for (const Quad& q : faces_of(map, bodies).open) {
        const int axis = q.normal.x != 0 ? 0 : (q.normal.y != 0 ? 1 : 2);
        const Vec3i u = q.corners[1] - q.corners[0], v = q.corners[3] - q.corners[0];
        const int wide = std::abs(u.x + u.y + u.z), high = std::abs(v.x + v.y + v.z);
        const Vec3i du = u / wide, dv = v / high;
        for (int j = 0; j < high; ++j)
            for (int i = 0; i < wide; ++i) {
                const Vec3i low = q.corners[0] + du * i + dv * j;
                const std::array<int, 4> p{point(low), point(low + du), point(low + du + dv), point(low + dv)};
                Vec3i cell = min(low, low + du + dv) - map.origin;
                if (q.normal[axis] > 0) --cell[axis];
                const float most = room_at(cell, q.normal);
                for (const int corner : p) room[static_cast<size_t>(corner)][axis] = std::min(room[static_cast<size_t>(corner)][axis], most);
                link(p[0], p[1], du), link(p[1], p[0], -du), link(p[3], p[2], du), link(p[2], p[3], -du);
                link(p[0], p[3], dv), link(p[3], p[0], -dv), link(p[1], p[2], dv), link(p[2], p[1], -dv);
                if (out.faces.size() == kMaxSmoothFaces) throw InvalidArgument("the scene has too much surface for a smooth mesh");
                out.faces.push_back({p, q.color});
            }
    }

    for (const Vec3i p : corners.points()) out.points.push_back(to_float(p));
    const std::vector<Vec3f> start = out.points;
    std::vector<Vec3f> next = start;
    constexpr int kRounds = 80, kTogether = 4096;
    for (int round = 0; round < kRounds; ++round) {
        // Every other round goes back a little further, or everything round would shrink.
        const float toward = round % 2 == 0 ? 0.5f : -0.53f;
        parallel_for(static_cast<int>(start.size() + kTogether - 1) / kTogether, [&](int batch) {
            const size_t first = static_cast<size_t>(batch) * kTogether;
            for (size_t i = first; i < std::min(first + kTogether, start.size()); ++i) {
                Vec3f sum{};
                float count = 0.0f;
                for (const int n : beside[i])
                    if (n >= 0) sum = sum + out.points[static_cast<size_t>(n)], count += 1.0f;
                const Vec3f moved = out.points[i] + (sum * (1.0f / count) - out.points[i]) * toward;
                for (int a = 0; a < 3; ++a) next[i][a] = std::clamp(moved[a], start[i][a] - room[i][a], start[i][a] + room[i][a]);
            }
        });
        std::swap(out.points, next);
    }

    out.normals.assign(out.points.size(), {});
    for (const SmoothMesh::Face& f : out.faces) {
        const auto at = [&](size_t i) { return out.points[static_cast<size_t>(f.points[i])]; };
        const Vec3f facing = cross(at(2) - at(0), at(3) - at(1));
        for (const int p : f.points) out.normals[static_cast<size_t>(p)] = out.normals[static_cast<size_t>(p)] + facing;
    }
    // Where voxels only touch at an edge, both sides may cancel out.
    for (Vec3f& n : out.normals) n = length(n) > 1e-6f ? normalize(n) : Vec3f{0.0f, 0.0f, 1.0f};
    return out;
}

void check_not_empty(size_t faces) {
    if (faces == 0) throw InvalidArgument("there is nothing to export");
}

std::string obj_text(const SmoothMesh& mesh, const std::string& material_file) {
    check_not_empty(mesh.faces.size());
    std::string out = kVoxelUnits + "mtllib " + material_file + "\nusemtl palette\n" + palette_places();
    std::array<char, 96> line{};
    const auto add = [&](const char* format, Vec3f v) {
        const Vec3f up = y_up(v);
        out.append(line.data(), static_cast<size_t>(std::snprintf(line.data(), line.size(), format, static_cast<double>(up.x), static_cast<double>(up.y), static_cast<double>(up.z))));
    };
    for (const Vec3f p : mesh.points) add("v %.4f %.4f %.4f\n", p);
    for (const Vec3f n : mesh.normals) add("vn %.4f %.4f %.4f\n", n);
    for (const SmoothMesh::Face& f : mesh.faces) {
        out += "f";
        for (const int p : f.points) {
            const std::string id = std::to_string(p + 1);
            out += " " + id + "/" + std::to_string(f.color) + "/" + id;
        }
        out += "\n";
    }
    return out;
}

std::string obj_text(const std::vector<Quad>& quads, const std::string& material_file) {
    check_not_empty(quads.size());
    VertexTable vertices;
    VertexTable normals;
    std::string faces;
    for (const Quad& q : quads) {
        const size_t n = normals.id(q.normal);
        faces += "f";
        for (const Vec3i c : q.corners) faces += " " + std::to_string(vertices.id(c)) + "/" + std::to_string(q.color) + "/" + std::to_string(n);
        faces += "\n";
    }
    std::string out = kVoxelUnits + "mtllib " + material_file + "\nusemtl palette\n";
    for (const Vec3i p : vertices.points()) out += "v " + text_of(p) + "\n";
    out += palette_places();
    for (const Vec3i n : normals.points()) out += "vn " + text_of(n) + "\n";
    return out + faces;
}

std::string mtl_text(const std::string& palette_image) {
    return "newmtl palette\nKd 1 1 1\nKs 0 0 0\nillum 1\nmap_Kd " + palette_image + "\n";
}

std::string ply_text(const std::vector<Quad>& quads, const Palette& palette) {
    check_not_empty(quads.size());
    std::string out = "ply\nformat ascii 1.0\nelement vertex " + std::to_string(quads.size() * 4) +
                      "\nproperty float x\nproperty float y\nproperty float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nelement face " +
                      std::to_string(quads.size()) + "\nproperty list uchar int vertex_indices\nend_header\n";
    for (const Quad& q : quads) {
        const Rgba c = palette[q.color];
        const std::string color = " " + std::to_string(c.r) + " " + std::to_string(c.g) + " " + std::to_string(c.b) + "\n";
        for (const Vec3i p : q.corners) out += text_of(p) + color;
    }
    for (size_t i = 0; i < quads.size(); ++i) {
        out += "4";
        for (size_t k = 0; k < 4; ++k) out += " " + std::to_string(i * 4 + k);
        out += "\n";
    }
    return out;
}

}  // namespace vxl
