#include "exports.hpp"

#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <set>
#include <tuple>

#include "core/export.hpp"
#include "core/paths.hpp"
#include "format/parallel.hpp"
#include "format/scene_io.hpp"
#include "render/image_io.hpp"

namespace vxl::mcp {
namespace {

constexpr int64_t kMaxSides = int64_t{1} << 23;  // of voxels, each of which can end up as a face of its own. That takes up to 4 GB
constexpr std::chrono::seconds kLongest{30};     // clients often give up after a minute

std::vector<std::byte> bytes_of(const std::string& text) {
    const auto bytes = std::as_bytes(std::span(text));
    return {bytes.begin(), bytes.end()};
}
std::vector<std::byte> png(const Image& image) { return png_bytes(image.width, image.height, std::as_bytes(std::span(image.pixels))); }

std::filesystem::path beside(const std::filesystem::path& place, const std::string& ending) {
    std::filesystem::path out = place;
    return out.replace_filename(from_utf8(to_utf8(place.stem()) + ending));
}

int64_t open_sides(const VoxelModel& model) {
    constexpr int kSide = kBlockSize + 2;
    constexpr std::array<size_t, 3> kSteps{1, size_t{kSide}, size_t{kSide} * kSide};
    const std::vector<PlacedBlock> blocks = blocks_of(model);
    std::atomic<int64_t> total = 0;
    parallel_for(static_cast<int>(blocks.size()), [&](int i) {
        const Box box = block_box(blocks[static_cast<size_t>(i)].at);
        const std::vector<uint8_t> near = dense_cells(model, {box.lo - Vec3i{1, 1, 1}, box.hi + Vec3i{1, 1, 1}});
        int64_t sides = 0;
        for_each_cell(box.size(), [&](Vec3i q) {
            const size_t at = offset_in({kSide, kSide, kSide}, q + Vec3i{1, 1, 1});
            if (near[at] == 0) return;
            for (const size_t step : kSteps) sides += (near[at - step] == 0 ? 1 : 0) + (near[at + step] == 0 ? 1 : 0);
        });
        total += sides;
    });
    return total;
}

// Meshes take far more memory than voxels, so a scene full of holes could need more than the computer has.
class Surface {
public:
    explicit Surface(const Document& doc) : doc_(doc) {}
    // A mesh of these.
    void add(std::span<const Instance> shown) {
        for (const Instance& i : shown) {
            const auto [it, added] = sides_.try_emplace(i.model);
            if (added) it->second = open_sides(model_at(doc_, i.model));
            total_ += it->second;
            if (total_ > kMaxSides) throw InvalidArgument("the visible voxels have more than " + std::to_string(kMaxSides) + " open sides, which is too much for one export. Hide some objects, or name one of them");
        }
    }
    void check_not_empty() const { vxl::check_not_empty(static_cast<size_t>(total_)); }

private:
    const Document& doc_;
    std::map<int, int64_t> sides_;  // of each model
    int64_t total_ = 0;
};

std::vector<Instance> visible_at(const Document& doc, int frame) {
    std::vector<Instance> out = flatten(doc, frame);
    std::erase_if(out, [](const Instance& i) { return !i.visible; });
    return out;
}

void check_surface(const Document& doc, int frame) {
    Surface surface(doc);
    surface.add(visible_at(doc, frame));
    surface.check_not_empty();
}

// An animation has a mesh for each way that the scene looks, or that one of its objects does.
void check_animated_surface(const Document& doc, bool separate) {
    using Place = std::tuple<int, uint8_t, int, int, int>;
    Surface surface(doc);
    std::set<std::vector<Place>> known;
    const auto add = [&](std::span<const Instance> shown, bool moves) {
        std::vector<Place> look;
        for (const Instance& i : shown) {
            const Vec3i at = moves ? Vec3i{} : i.transform.translation;
            look.emplace_back(i.model, encode_rotation(i.transform.rotation), at.x, at.y, at.z);
        }
        if (known.insert(std::move(look)).second) surface.add(shown);
    };
    for (const int frame : key_frames(doc)) {
        const std::vector<Instance> shown = visible_at(doc, frame);
        if (!separate) add(shown, false);
        else
            for (const Instance& i : shown) add(std::span(&i, 1), true);
    }
    surface.check_not_empty();
}

GameModel model_in_time(const Document& doc, int frame, const GameOptions& options) {
    StopFlag stop = false;
    std::future<GameModel> making = std::async(std::launch::async, [&] { return game_model(doc, frame, options, stop); });
    stop = making.wait_for(kLongest) == std::future_status::timeout;
    try {
        return making.get();
    } catch (const Stopped&) {
        throw InvalidArgument("making the mesh takes longer than " + std::to_string(kLongest.count()) + " seconds. Export fewer objects, levels or pixels per voxel");
    }
}

}  // namespace

InvalidArgument unknown_ending(const std::filesystem::path& place, const std::string& endings) { return InvalidArgument("the name must end in " + endings + ", not \"" + to_utf8(place.extension()) + "\""); }

ExportedFiles mesh_files(const Document& doc, int frame, const std::filesystem::path& place, bool rounded) {
    const std::string ending = extension_of(place);
    if (ending != ".obj" && ending != ".ply" && ending != ".glb") throw unknown_ending(place, ".obj, .ply or .glb");
    if (rounded && ending != ".obj") throw InvalidArgument("only .obj files can be rounded");
    check_surface(doc, frame);
    if (ending == ".ply") return {{place, bytes_of(ply_text(scene_mesh(doc, frame), doc.palette))}};
    if (ending == ".glb") return {{place, glb_bytes(scene_mesh(doc, frame), doc.palette, *doc.materials)}};
    const std::filesystem::path material = beside(place, ".mtl"), image = beside(place, "_palette.png");
    const std::string name = to_utf8(material.filename());
    const std::string model = rounded ? obj_text(smooth_mesh(brickmap_of_instances(doc, flatten(doc, frame))), name) : obj_text(scene_mesh(doc, frame), name);
    return {{place, bytes_of(model)}, {material, bytes_of(mtl_text(to_utf8(image.filename())))}, {image, png(palette_image(doc.palette))}};
}

GameExport game_files(const Document& doc, int frame, const std::filesystem::path& place, const GameOrder& order) {
    const std::string ending = extension_of(place);
    if (ending != ".obj" && ending != ".glb") throw unknown_ending(place, ".glb or .obj");
    if (order.options.animated && ending != ".glb") throw InvalidArgument("only .glb files can hold an animation");
    order.options.animated ? check_animated_surface(doc, order.options.separate) : check_surface(doc, frame);
    const GameModel model = with_pivot(model_in_time(doc, frame, order.options), order.pivot);
    const GameTextures textures = textures_of(model, doc.palette, *doc.materials);
    const bool glows = !textures.glow.pixels.empty();
    GameExport out;
    out.texture_width = model.width;
    out.texture_height = model.height;
    out.frames = model.frames;
    for (int level = 0; level < order.options.levels; ++level) out.triangles.push_back(triangles_of(model, static_cast<size_t>(level)));
    if (ending == ".glb") {
        out.files.push_back({place, game_glb(model, {png(textures.color), png(textures.surface), glows ? png(textures.glow) : std::vector<std::byte>{}}, textures.glow_strength, order.voxel_size)});
        return out;
    }
    const std::filesystem::path material = beside(place, ".mtl"), color = beside(place, "_color.png"), glow = beside(place, "_glow.png");
    const ObjFiles texts = game_obj(model, to_utf8(material.filename()), to_utf8(color.filename()), glows ? to_utf8(glow.filename()) : "", order.voxel_size);
    out.files = {{place, bytes_of(texts.model)}, {material, bytes_of(texts.material)}, {color, png(textures.color)}};
    if (glows) out.files.push_back({glow, png(textures.glow)});
    return out;
}

}  // namespace vxl::mcp
