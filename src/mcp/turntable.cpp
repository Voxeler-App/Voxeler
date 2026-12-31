#include "turntable.hpp"

#include <array>
#include <cmath>

#include "core/paths.hpp"
#include "core/render_settings.hpp"
#include "core/vox_io.hpp"
#include "exports.hpp"
#include "platform/video.hpp"
#include "render/image_io.hpp"

namespace vxl::mcp {
namespace {

bool is_mp4(const std::filesystem::path& place) { return extension_of(place) == ".mp4"; }
bool is_video(const std::filesystem::path& place) { return is_mp4(place) || extension_of(place) == ".gif"; }

bool is_transparent(const Document& doc) { return render_settings_from(doc.render_objects).backdrop == Backdrop::Transparent; }

double seconds_since(std::chrono::steady_clock::time_point start) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); }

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

void make_folder(const std::filesystem::path& place) {
    std::error_code error;
    std::filesystem::create_directory(place, error);
    if (!std::filesystem::is_directory(place, error)) throw FileError("cannot make the folder " + to_utf8(place));
}

}  // namespace

Turntable::Turntable(const Folders& folders, Document doc, TurntableOrder order) : folders_(folders), order_(std::move(order)) {
    const bool video = is_video(order_.place);
    if (!video && order_.place.has_extension()) throw unknown_ending(order_.place, ".mp4 or .gif, or have no ending for a folder of pictures");
    if (is_mp4(order_.place)) check_mp4(doc, order_.first);
    if (!video && std::filesystem::exists(order_.place) && !std::filesystem::is_directory(order_.place)) throw FileError(to_utf8(order_.place) + " is a file. Name a folder");
    check_writable(files_of(order_), order_.overwrite);
    if (!video) make_folder(order_.place);
    work_ = std::async(std::launch::async, [this, video, scene = std::move(doc)] {
        video ? make_video(scene) : make_pictures(scene);
        seconds_ = seconds_since(start_);
    });
}

Turntable::~Turntable() { stop(); }

void Turntable::stop() {
    stop_ = true;
    if (work_.valid()) work_.wait();
}

void Turntable::check_place(const std::filesystem::path& file) const {
    if (folders_.place_of(to_utf8(file)) != file) throw FileError(to_utf8(file) + " leads to another place by now");
    check_writable(std::array{file}, order_.overwrite);
}

void Turntable::go_around(const Document& doc, const std::function<void(std::span<const std::byte>)>& use) {
    Photographer().go_around(doc, {order_.first, order_.frames, [this](double share) { share_ = share; }, [&](std::span<const std::byte> rgba) {
        use(rgba);
        ++done_;
    }}, stop_);
}

void Turntable::make_pictures(const Document& doc) {
    go_around(doc, [&](std::span<const std::byte> rgba) {
        const std::filesystem::path file = order_.place / numbered_png(static_cast<size_t>(done_));
        check_place(file);
        write_file(file, png_bytes(order_.first.width, order_.first.height, rgba));
    });
}

void Turntable::make_video(const Document& doc) {
    const auto video = platform::create_video(order_.place, {order_.first.width, order_.first.height, platform::kVideoRate, is_transparent(doc)});
    go_around(doc, [&](std::span<const std::byte> rgba) { video->add(rgba); });
    check_place(order_.place);
    video->finish();
}

Json Turntable::facts() const {
    Json out = Json::Members{{"pictures", order_.frames.size()}, {"done", done_.load()}};
    const auto rounded = [](double seconds) { return static_cast<int>(std::lround(seconds)); };
    if (!wait(std::chrono::seconds(0))) {
        out.set("state", "working");
        if (const double share = share_; share > 0.0) out.set("seconds_left", rounded(seconds_since(start_) * (1.0 - share) / share));
        return out;
    }
    try {
        work_.get();
    } catch (const Stopped&) {
        out.set("state", "stopped");
        return out;
    }
    out.set("state", "finished");
    out.set("seconds", rounded(seconds_));
    out.set(is_video(order_.place) ? "file" : "folder", to_utf8(order_.place));
    return out;
}

}  // namespace vxl::mcp
