#include "video.hpp"

#include <algorithm>

#include "core/gif.hpp"
#include "core/paths.hpp"
#include "partial_file.hpp"

namespace vxl::platform {
namespace {

class GifVideo final : public Video {
public:
    GifVideo(const std::filesystem::path& path, const VideoFormat& format) : file_(path), gif_(format.width, format.height, format.images_per_second, format.see_through) { file_.write(gif_.begin()); }

    void add(std::span<const std::byte> rgba) override {
        std::vector<Rgba> pixels(rgba.size() / sizeof(Rgba));
        std::copy(rgba.begin(), rgba.end(), std::as_writable_bytes(std::span(pixels)).begin());
        file_.write(gif_.add(pixels));
    }

    void finish() override {
        file_.write(GifEncoder::end());
        file_.finish();
    }

private:
    PartialFile file_;
    GifEncoder gif_;
};

}  // namespace

std::unique_ptr<Video> create_video(const std::filesystem::path& path, const VideoFormat& format) {
    if (extension_of(path) == ".gif") return std::make_unique<GifVideo>(path, format);
    return create_mp4(path, format);
}

}  // namespace vxl::platform
