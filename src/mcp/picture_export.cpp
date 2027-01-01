#include "picture_export.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

#include "core/paths.hpp"
#include "core/vox_io.hpp"
#include "render/image_io.hpp"
#include "scene_file.hpp"
#include "workshop.hpp"

namespace vxl::mcp {
namespace {

constexpr size_t kMostScenes = 1000, kNamesTold = 100;
constexpr int kShownSide = 1568, kSheetSide = 2 * kShownSide;  // Claude sees no more than the first
constexpr const char* kSheet = "_all";

using Paths = std::vector<std::filesystem::path>;

struct Job {
    Folders folders;
    PicturesOrder order;
    Paths scenes, pictures;  // as many of both, from the folders they are in
};

std::string listed(const Paths& paths) {
    constexpr size_t kTold = 10;
    std::string out;
    for (const std::filesystem::path& p : std::span(paths).first(std::min(paths.size(), kTold))) out += (out.empty() ? "" : ", ") + to_utf8(p);
    return paths.size() > kTold ? out + " and " + std::to_string(paths.size() - kTold) + " more" : out;
}

// By their path from the folder, in order. Leaves out links, and what is hidden.
Paths scenes_in(const std::filesystem::path& folder) {
    Paths out;
    for (auto i = std::filesystem::recursive_directory_iterator(folder); i != std::filesystem::recursive_directory_iterator(); ++i) {
        if (to_utf8(i->path().filename()).starts_with('.')) i.disable_recursion_pending();
        else if (!i->is_symlink() && i->is_regular_file() && is_scene(i->path())) out.push_back(i->path().lexically_relative(folder));
        if (out.size() > kMostScenes) throw InvalidArgument(to_utf8(folder) + " has more than " + std::to_string(kMostScenes) + " scenes. Name a folder in it");
    }
    if (out.empty()) throw InvalidArgument("there are no .vxlr or .vox files in " + to_utf8(folder));
    std::ranges::sort(out);
    return out;
}

Paths scenes_in_all(const Paths& folders) {
    const Paths first = scenes_in(folders.front());
    for (const std::filesystem::path& folder : std::span(folders).subspan(1)) {
        Paths alone;
        std::ranges::set_symmetric_difference(first, scenes_in(folder), std::back_inserter(alone));
        if (!alone.empty()) throw InvalidArgument("every folder needs the same files. Only in one of " + to_utf8(folders.front()) + " and " + to_utf8(folder) + ": " + listed(alone));
    }
    return first;
}

// a.vox becomes a.png, or a.vox.png when there is an a.vxlr as well.
Paths pictures_of(const Paths& scenes) {
    const auto bare = [](std::filesystem::path p) { return p.replace_extension(); };
    std::map<std::filesystem::path, int> known{{kSheet, 1}};
    for (const std::filesystem::path& p : scenes) ++known[bare(p)];
    Paths out;
    for (const std::filesystem::path& p : scenes) out.push_back(from_utf8(to_utf8(known[bare(p)] > 1 ? p : bare(p)) + ".png"));
    return out;
}

// Each after the one it is in.
std::set<std::filesystem::path> folders_for(const Job& job) {
    std::set<std::filesystem::path> out{job.order.to};
    for (const std::filesystem::path& p : job.pictures)
        for (std::filesystem::path inner = p.parent_path(); !inner.empty(); inner = inner.parent_path()) out.insert(job.order.to / inner);
    return out;
}

void make_folders(const Job& job) {
    const std::set<std::filesystem::path> wanted = folders_for(job);
    for (const std::filesystem::path& folder : wanted) {
        if (!std::filesystem::exists(std::filesystem::symlink_status(folder))) continue;
        if (job.folders.place_of(to_utf8(folder)) != folder) throw FileError(to_utf8(folder) + " is a link");
        if (!std::filesystem::is_directory(folder)) throw FileError(to_utf8(folder) + " is a file. Name a folder");
    }
    Paths files;
    for (const std::filesystem::path& p : job.pictures) files.push_back(job.order.to / p);
    files.push_back(job.order.to / (std::string(kSheet) + ".png"));
    check_writable(files, job.order.overwrite);
    for (const std::filesystem::path& folder : wanted) make_folder(folder);
}

Document scene_at(const Job& job, const std::filesystem::path& place) {
    if (job.folders.place_of(to_utf8(place)) != place) throw FileError(to_utf8(place) + " leads to another place by now");
    check_readable(place);
    try {
        Document doc = read_scene(place);
        // From nothing, since a look alone would keep a background color of the file.
        if (job.order.look) doc.render_objects = with_render_settings(doc.render_objects, with_look({}, *job.order.look));
        return doc;
    } catch (const std::exception& e) {
        throw FileError(to_utf8(place) + ": " + e.what());
    }
}

std::vector<Document> versions_of(const Job& job, const std::filesystem::path& scene) {
    std::vector<Document> out;
    for (const std::filesystem::path& folder : job.order.from) out.push_back(scene_at(job, folder / scene));
    std::vector<const Document*> all;
    for (const Document& doc : out) all.push_back(&doc);
    check_room(all, kMaxVoxelBytes);
    return out;
}

Image filled(int width, int height, Rgba color) { return {width, height, std::vector<Rgba>(static_cast<size_t>(width) * static_cast<size_t>(height), color)}; }

void paste(Image& onto, const Image& from, int x, int y) {
    for (int row = 0; row < from.height; ++row) {
        const auto offset = [](const Image& image, int at_x, int at_y) { return static_cast<std::ptrdiff_t>(at_y) * image.width + at_x; };
        std::copy_n(from.pixels.begin() + offset(from, 0, row), from.width, onto.pixels.begin() + offset(onto, x, y + row));
    }
}

Image side_by_side(const std::vector<Image>& images) {
    Image out = filled(images.front().width * static_cast<int>(images.size()), images.front().height, {});
    for (size_t i = 0; i < images.size(); ++i) paste(out, images[i], static_cast<int>(i) * images[i].width, 0);
    return out;
}

std::vector<std::byte> png_of(const Image& image) { return png_bytes(image.width, image.height, std::as_bytes(std::span(image.pixels))); }

// All pictures in rows, each as much smaller as it takes for them to fit.
class Sheet {
public:
    Sheet(int count, int width, int height) : columns_(std::clamp(static_cast<int>(std::lround(std::sqrt(kShape * count * height / width))), 1, count)) {
        const int rows = (count + columns_ - 1) / columns_;
        const auto side = [](int pictures, int size) { return kGap + pictures * (size + kGap); };
        do {
            ++smaller_;
            width_ = std::max(width / smaller_, 1);
            height_ = std::max(height / smaller_, 1);
        } while (std::max(side(columns_, width_), side(rows, height_)) > kSheetSide);
        image_ = filled(side(columns_, width_), side(rows, height_), {32, 32, 32, 255});
    }

    void add(const Image& picture) {
        paste(image_, shrunk(picture, smaller_), kGap + count_ % columns_ * (width_ + kGap), kGap + count_ / columns_ * (height_ + kGap));
        ++count_;
    }
    const Image& image() const { return image_; }
    int columns() const { return columns_; }

private:
    static constexpr int kGap = 8;
    static constexpr double kShape = 1.5;  // width to height

    int columns_, width_ = 0, height_ = 0;  // of one picture
    int smaller_ = 0, count_ = 0;
    Image image_;
};

Image shown(const Image& image) { return shrunk(image, (std::max(image.width, image.height) + kShownSide - 1) / kShownSide); }

Answer make_pictures(const Job& job, Background::Progress& progress) {
    const PicturesOrder& order = job.order;
    const int versions = static_cast<int>(order.from.size());
    Photographer photographer;
    Sheet sheet(static_cast<int>(job.scenes.size()), order.shot.width * versions, order.shot.height);
    const auto write = [&](const std::filesystem::path& place, const Image& image) {
        check_still_writable(job.folders, place, order.overwrite);
        write_file(place, png_of(image));
    };
    for (size_t i = 0; i < job.scenes.size(); ++i) {
        const Image picture = side_by_side(photographer.take_alike(versions_of(job, job.scenes[i]), order.shot, progress.stop));
        write(order.to / job.pictures[i], picture);
        sheet.add(picture);
        progress.done += versions;
        progress.share = static_cast<double>(i + 1) / static_cast<double>(job.scenes.size());
    }
    const std::filesystem::path all = order.to / (std::string(kSheet) + ".png");
    write(all, sheet.image());
    Json::List names;
    for (const std::filesystem::path& p : std::span(job.pictures).first(std::min(job.pictures.size(), kNamesTold))) names.push_back(to_utf8(p));
    Json facts = Json::Members{{"folder", to_utf8(order.to)}, {"files", std::move(names)}, {"sheet", to_utf8(all)}, {"sheet_columns", sheet.columns()}};
    if (job.pictures.size() > kNamesTold) facts.set("not_listed", job.pictures.size() - kNamesTold);
    return {std::move(facts), png_of(shown(sheet.image()))};
}

}  // namespace

std::unique_ptr<Background> start_pictures(const Folders& folders, PicturesOrder order) {
    Paths scenes = scenes_in_all(order.from), pictures = pictures_of(scenes);
    const size_t count = scenes.size() * order.from.size();
    const Job job{folders, std::move(order), std::move(scenes), std::move(pictures)};
    make_folders(job);
    return std::make_unique<Background>(count, [job](Background::Progress& progress) { return make_pictures(job, progress); });
}

}  // namespace vxl::mcp
