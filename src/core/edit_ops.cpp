#include "edit_ops.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <memory>
#include <utility>

#include "parallel.hpp"

namespace vxl {
namespace {

// Calls f(start of the row in the scene of the model, its cells) for every row of 16 in every block.
template <typename F>
void for_each_row(const VoxelModel& model, const F& f) {
    for (const PlacedBlock& b : blocks_of(model))
        for_each_cell({1, kBlockSize, kBlockSize}, [&](Vec3i q) { f(b.at * kBlockSize + q, b.cells->data() + cell_in_block(q)); });
}

// Adds the voxels of a model to another one, shifted. What lands outside is left out.
void add_shifted(VoxelModel& out, const VoxelModel& model, Vec3i offset) {
    const bool aligned = cell_in_block(offset) == 0;
    CellWriter write(out);
    for (const PlacedBlock& b : blocks_of(model)) {
        const Box to = moved(overlap(block_box(b.at), model.box()), offset), kept = overlap(to, out.box());
        if (std::min({kept.size().x, kept.size().y, kept.size().z}) <= 0) continue;
        if (aligned && kept == to && !out.block(block_of(to.lo))) {
            out.share_block(block_of(to.lo), model, b.at);
            continue;
        }
        for_each_cell(kept.size(), [&](Vec3i q) {
            const Vec3i p = kept.lo + q;
            if (const uint8_t color = (*b.cells)[cell_in_block(p - offset)]) write.set(p, color);
        });
    }
}

}  // namespace

std::optional<Box> content_bounds(const VoxelModel& model) {
    std::optional<Box> out;
    for (const PlacedBlock& b : blocks_of(model)) {
        const Box box = block_box(b.at);
        if (out && joined(out, box) == *out) continue;
        for_each_cell({1, kBlockSize, kBlockSize}, [&](Vec3i q) {
            for_each_in_row(b.cells->data() + cell_in_block(q), [&](int x, uint8_t) {
                const Vec3i p = box.lo + Vec3i{x, q.y, q.z};
                out = joined(out, box_between(p, p));
            });
        });
    }
    return out;
}

Rotation quarter_turn(int axis) {
    switch (axis) {
        case 0: return {{Vec3i{1, 0, 0}, Vec3i{0, 0, -1}, Vec3i{0, 1, 0}}};
        case 1: return {{Vec3i{0, 0, 1}, Vec3i{0, 1, 0}, Vec3i{-1, 0, 0}}};
        case 2: return {{Vec3i{0, -1, 0}, Vec3i{1, 0, 0}, Vec3i{0, 0, 1}}};
        default: throw InvalidArgument("axis out of range: " + std::to_string(axis));
    }
}

Rotation reflection(int axis) {
    if (axis < 0 || axis > 2) throw InvalidArgument("axis out of range: " + std::to_string(axis));
    Rotation r;
    r.rows[static_cast<size_t>(axis)] = -r.rows[static_cast<size_t>(axis)];
    return r;
}

VoxelModel transformed(const VoxelModel& model, const Rotation& rotation) {
    if (rotation == Rotation{}) return model;
    constexpr Vec3i one{1, 1, 1};
    const Vec3i size = model.size(), to = turned_size(size, rotation);
    VoxelModel out(to);
    // Doubled coordinates about the center keep cell centers whole.
    const Vec3i first = (rotation * (one - size) + to - one) / 2, along = rotation * unit_axis(0);
    CellWriter write(out);
    for_each_row(model, [&](Vec3i start, const uint8_t* row) {
        const Vec3i from = first + rotation * start;
        for_each_in_row(row, [&](int x, uint8_t color) { write.set(from + along * x, color); });
    });
    return out;
}

Rotation turn_from_up(Vec3i normal) {
    const Rotation x = quarter_turn(0), y = quarter_turn(1);
    for (const Rotation& r : {Rotation{}, x, x * x, x * x * x, y, y * y * y})
        if (r * Vec3i{0, 0, 1} == normal) return r;
    throw InvalidArgument("not a face normal");
}

Rotation turn_onto_face(Vec3i normal) {
    if (dot(normal, normal) != 1) throw InvalidArgument("not a face normal");
    const Vec3i up = normal.z != 0 ? Vec3i{0, 1, 0} : Vec3i{0, 0, 1};
    return Rotation{{cross(up, normal), up, normal}}.transposed();
}

VoxelModel shifted_wrapping(const VoxelModel& model, Vec3i delta) {
    const Vec3i size = model.size();
    Vec3i by;
    for (int a = 0; a < 3; ++a) by[a] = ((delta[a] % size[a]) + size[a]) % size[a];
    VoxelModel out(size);
    CellWriter write(out);
    for_each_voxel(model, [&](Vec3i p, uint8_t color) {
        Vec3i to = p + by;
        for (int a = 0; a < 3; ++a) to[a] -= to[a] >= size[a] ? size[a] : 0;
        write.set(to, color);
    });
    return out;
}

VoxelModel resized(const VoxelModel& model, Vec3i size, Vec3i content_offset) {
    VoxelModel out(size);
    add_shifted(out, model, content_offset);
    return out;
}

VoxelModel cropped(const VoxelModel& model, const Box& kept) {
    VoxelModel out(model.size());
    CellWriter write(out);
    for (const PlacedBlock& b : blocks_of(model)) {
        const Box all = overlap(block_box(b.at), model.box()), part = overlap(all, kept);
        if (part == all) out.share_block(b.at, model, b.at);
        else if (touches(all, kept))
            for_each_cell(part.size(), [&](Vec3i q) {
                if (const uint8_t color = (*b.cells)[cell_in_block(part.lo + q)]) write.set(part.lo + q, color);
            });
    }
    return out;
}

Patch with_room(Patch patch, const Box& cells) {
    const Box now = moved(patch.voxels.box(), patch.origin);
    Box grown = now;
    for (int a = 0; a < 3; ++a) {
        const int most = longest_side(grown.size(), a);
        grown.lo[a] = std::max(std::min(now.lo[a], cells.lo[a]), now.hi[a] - most);
        grown.hi[a] = std::min(std::max(now.hi[a], cells.hi[a]), grown.lo[a] + most);
    }
    if (grown == now) return patch;
    return {grown.lo, resized(patch.voxels, grown.size(), now.lo - grown.lo)};
}

VoxelModel fitted(const VoxelModel& model) {
    const auto b = content_bounds(model);
    return b ? resized(model, b->size(), -b->lo) : model;
}

VoxelModel hollowed(const VoxelModel& model) {
    const std::vector<PlacedBlock> blocks = blocks_of(model);
    std::vector<Block> left(blocks.size());
    parallel_for(static_cast<int>(blocks.size()), [&](int i) {
        const PlacedBlock& b = blocks[static_cast<size_t>(i)];
        constexpr int kSide = kBlockSize + 2;
        const Vec3i one{1, 1, 1};
        const std::vector<uint8_t> near = dense_cells(model, {b.at * kBlockSize - one, (b.at + one) * kBlockSize + one});
        constexpr std::array<size_t, 3> steps{1, size_t{kSide}, size_t{kSide} * kSide};
        size_t cell = 0;
        for_each_cell({kBlockSize, kBlockSize, kBlockSize}, [&](Vec3i q) {
            const size_t at = static_cast<size_t>(q.x + 1) + steps[1] * static_cast<size_t>(q.y + 1) + steps[2] * static_cast<size_t>(q.z + 1);
            const bool inner = std::all_of(steps.begin(), steps.end(), [&](size_t step) { return near[at - step] != 0 && near[at + step] != 0; });
            left[static_cast<size_t>(i)][cell++] = inner ? uint8_t{0} : near[at];
        });
    });
    VoxelModel out = model;
    for (size_t i = 0; i < blocks.size(); ++i) {
        if (left[i] == *blocks[i].cells) continue;
        out.edit_block(blocks[i].at) = left[i];
        out.drop_if_empty(blocks[i].at);
    }
    return out;
}

VoxelModel filled(const VoxelModel& model) {
    const Vec3i blocks = model.blocks();
    const auto index = [&](Vec3i b) { return static_cast<size_t>(b.x) + static_cast<size_t>(blocks.x) * (static_cast<size_t>(b.y) + static_cast<size_t>(blocks.y) * static_cast<size_t>(b.z)); };
    // An empty block is reached as a whole, one with voxels cell by cell.
    std::vector<uint8_t> reached_block(static_cast<size_t>(volume(blocks)));
    std::vector<std::unique_ptr<std::bitset<std::tuple_size_v<Block>>>> reached(reached_block.size());
    std::vector<Vec3i> open_blocks, open_cells;
    const auto visit = [&](Vec3i p) {
        if (!model.contains(p)) return;
        const Vec3i b = block_of(p);
        const size_t i = index(b);
        const Block* block = model.block(b);
        if (!block) {
            if (!std::exchange(reached_block[i], uint8_t{1})) open_blocks.push_back(b);
            return;
        }
        const size_t cell = cell_in_block(p);
        if (!reached[i]) reached[i] = std::make_unique<std::bitset<std::tuple_size_v<Block>>>();
        if ((*block)[cell] || reached[i]->test(cell)) return;
        reached[i]->set(cell);
        open_cells.push_back(p);
    };
    const auto visit_side = [&](const Box& box, int axis, int at) {
        Box side = box;
        side.lo[axis] = at, side.hi[axis] = at + 1;
        // One cell is enough to reach all of an empty block.
        if (model.contains(side.lo) && !model.block(block_of(side.lo))) visit(side.lo);
        else for_each_cell(side.size(), [&](Vec3i q) { visit(side.lo + q); });
    };
    const Vec3i end = model.size();
    for_each_cell(blocks, [&](Vec3i b) {
        const Box box = overlap(block_box(b), model.box());
        for (int a = 0; a < 3; ++a) {
            if (box.lo[a] == 0) visit_side(box, a, 0);
            if (box.hi[a] == end[a]) visit_side(box, a, end[a] - 1);
        }
    });
    while (!open_blocks.empty() || !open_cells.empty()) {
        if (!open_cells.empty()) {
            const Vec3i p = open_cells.back();
            open_cells.pop_back();
            for (int a = 0; a < 3; ++a) visit(p + unit_axis(a)), visit(p - unit_axis(a));
            continue;
        }
        const Box box = block_box(open_blocks.back());
        open_blocks.pop_back();
        for (int a = 0; a < 3; ++a) visit_side(box, a, box.lo[a] - 1), visit_side(box, a, box.hi[a]);
    }

    std::array<int64_t, 256> uses{};
    for_each_voxel(model, [&](Vec3i, uint8_t c) { ++uses[c]; });
    const auto color = static_cast<uint8_t>(std::max_element(uses.begin() + 1, uses.end()) - uses.begin());
    VoxelModel full({kBlockSize, kBlockSize, kBlockSize}), out = model;
    full.edit_block({}).fill(color);
    for_each_cell(blocks, [&](Vec3i b) {
        const size_t i = index(b);
        if (!model.block(b)) {
            if (!reached_block[i]) out.share_block(b, full, {});
            return;
        }
        const Box box = overlap(block_box(b), model.box());
        for_each_cell(box.size(), [&](Vec3i q) {
            const size_t cell = cell_in_block(q);
            if ((*model.block(b))[cell] == 0 && !(reached[i] && reached[i]->test(cell))) out.set(box.lo + q, color);
        });
    });
    return out;
}

VoxelModel scaled(const VoxelModel& model, Vec3i size) {
    VoxelModel out(size);
    // Where the cells of the model end up along each axis. Shrinking leaves some out.
    std::array<std::vector<std::pair<int, int>>, 3> targets;
    for (int a = 0; a < 3; ++a) {
        auto& target = targets[static_cast<size_t>(a)];
        target.resize(static_cast<size_t>(model.size()[a]));
        for (int i = 0; i < size[a]; ++i) {
            auto& [low, high] = target[static_cast<size_t>((int64_t{2} * i + 1) * model.size()[a] / (int64_t{2} * size[a]))];
            if (high == 0) low = i;
            high = i + 1;
        }
    }
    CellWriter write(out);
    for_each_voxel(model, [&](Vec3i p, uint8_t color) {
        const auto x = targets[0][static_cast<size_t>(p.x)], y = targets[1][static_cast<size_t>(p.y)], z = targets[2][static_cast<size_t>(p.z)];
        for (int k = z.first; k < z.second; ++k)
            for (int j = y.first; j < y.second; ++j)
                for (int i = x.first; i < x.second; ++i) write.set({i, j, k}, color);
    });
    return out;
}

VoxelModel repeated(const VoxelModel& model, Vec3i counts) {
    const Vec3i size = model.size();
    if (std::min({counts.x, counts.y, counts.z}) < 1 || std::max({counts.x, counts.y, counts.z}) > kMaxModelSize) throw InvalidArgument("repeat counts must be 1 to " + std::to_string(kMaxModelSize));
    VoxelModel out(size * counts);
    for_each_cell(counts, [&](Vec3i copy) { add_shifted(out, model, copy * size); });
    return out;
}

VoxelModel remapped(const VoxelModel& model, const std::array<uint8_t, 256>& map) {
    if (map[0] != 0) throw InvalidArgument("empty space cannot get a color");
    VoxelModel out = model;
    for (const PlacedBlock& b : blocks_of(model)) {
        if (std::all_of(b.cells->begin(), b.cells->end(), [&](uint8_t c) { return map[c] == c; })) continue;
        for (uint8_t& c : out.edit_block(b.at)) c = map[c];
        out.drop_if_empty(b.at);
    }
    return out;
}

VoxelModel recolored(const VoxelModel& model, uint8_t from, uint8_t to) {
    std::array<uint8_t, 256> map{};
    for (size_t i = 0; i < map.size(); ++i) map[i] = static_cast<uint8_t>(i);
    map[from] = to;
    return remapped(model, map);
}

std::optional<Patch> lifted(const VoxelModel& model, const VoxelModel& marks) {
    const VoxelModel chosen = with_marked(VoxelModel(model.size()), model, marks, [](uint8_t c) { return c; });
    const auto box = content_bounds(chosen);
    if (!box) return std::nullopt;
    return Patch{box->lo, resized(chosen, box->size(), -box->lo)};
}

VoxelModel without_marked(const VoxelModel& model, const VoxelModel& marks) {
    return with_marked(model, model, marks, [](uint8_t) { return uint8_t{0}; });
}

VoxelModel painted(const VoxelModel& model, const VoxelModel& marks, uint8_t color) {
    return with_marked(model, model, marks, [&](uint8_t) { return color; });
}

VoxelModel pasted(const VoxelModel& model, const Patch& patch) {
    VoxelModel out = model;
    CellWriter write(out);
    for_each_voxel(patch.voxels, [&](Vec3i p, uint8_t c) {
        if (const Vec3i q = p + patch.origin; out.contains(q)) write.set(q, c);
    });
    return out;
}

VoxelModel marks_under(const Patch& patch, Vec3i model_size) {
    std::array<uint8_t, 256> map;
    map.fill(1);
    map[0] = 0;
    return remapped(resized(patch.voxels, model_size, patch.origin), map);
}

}  // namespace vxl
