#include "turntable.hpp"

#include "core/paths.hpp"
#include "core/render_settings.hpp"
#include "core/vox_io.hpp"
#include "exports.hpp"
#include "platform/video.hpp"
#include "render/image_io.hpp"

namespace vxl::mcp {
namespace {

struct Job {
    Folders folders;
    Document doc;
    TurntableOrder order;
};

bool is_mp4(const std::filesystem::path& place) { return extension_of(place) == ".mp4"; }
bool is_video(const std::filesystem::path& place) { return is_mp4(place) || extension_of(place) == ".gif"; }

bool is_transparent(const Document& doc) { return render_settings_from(doc.render_objects).backdrop == Backdrop::Transparent; }

void check_mp4(const Document& doc, const Shot& shot) {
    if (shot.width % 2 || shot.height % 2) throw InvalidArgument("an .mp4 file needs an even width and height");
    if (is_transparent(doc)) throw InvalidArgument("the scene has a transparent background, which an .mp4 file cannot have. Write a .gif or pictures into a folder instead");
}

// Also those of an unfinished video.
std::vector<std::filesystem::path> files_of(const TurntableOrder& order) {
    std::filesystem::path partial = order.place;
    partial += ".part";
    if (is_video(order.place)) return {order.place, partial};
    std::vector<std::filesystem::path> out;
    for (size_t i = 0; i < order.frames.size(); ++i) out.push_back(order.place / numbered_png(i));
    return out;
}

void go_around(const Job& job, Background::Progress& progress, const std::function<void(std::span<const std::byte>)>& use) {
    Photographer().go_around(job.doc, {job.order.first, job.order.frames, [&](double share) { progress.share = share; }, [&](std::span<const std::byte> rgba) {
        use(rgba);
        ++progress.done;
    }}, progress.stop);
}

Answer make_pictures(const Job& job, Background::Progress& progress) {
    const TurntableOrder& order = job.order;
    go_around(job, progress, [&](std::span<const std::byte> rgba) {
        const std::filesystem::path file = order.place / numbered_png(static_cast<size_t>(progress.done));
        check_still_writable(job.folders, file, order.overwrite);
        write_file(file, png_bytes(order.first.width, order.first.height, rgba));
    });
    return {Json::Members{{"folder", to_utf8(order.place)}}};
}

Answer make_video(const Job& job, Background::Progress& progress) {
    const TurntableOrder& order = job.order;
    const auto video = platform::create_video(order.place, {order.first.width, order.first.height, platform::kVideoRate, is_transparent(job.doc)});
    go_around(job, progress, [&](std::span<const std::byte> rgba) { video->add(rgba); });
    check_still_writable(job.folders, order.place, order.overwrite);
    video->finish();
    return {Json::Members{{"file", to_utf8(order.place)}}};
}

}  // namespace

std::unique_ptr<Background> start_turntable(const Folders& folders, Document doc, TurntableOrder order) {
    const bool video = is_video(order.place);
    if (!video && order.place.has_extension()) throw unknown_ending(order.place, ".mp4 or .gif, or have no ending for a folder of pictures");
    if (is_mp4(order.place)) check_mp4(doc, order.first);
    if (!video && std::filesystem::exists(order.place) && !std::filesystem::is_directory(order.place)) throw FileError(to_utf8(order.place) + " is a file. Name a folder");
    check_writable(files_of(order), order.overwrite);
    if (!video) make_folder(order.place);
    const size_t pictures = order.frames.size();
    return std::make_unique<Background>(pictures, [video, job = Job{folders, std::move(doc), std::move(order)}](Background::Progress& progress) { return video ? make_video(job, progress) : make_pictures(job, progress); });
}

}  // namespace vxl::mcp
