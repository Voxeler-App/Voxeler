#include <algorithm>
#include <fstream>

#include "core/errors.hpp"
#include "core/gif.hpp"
#include "core/paths.hpp"
#include "video.hpp"

namespace vxl::platform {
namespace {

class GifVideo final : public Video {
public:
    GifVideo(const std::filesystem::path& path, const VideoFormat& format) : path_(path), partial_(path), gif_(format.width, format.height, format.images_per_second, format.see_through) {
        partial_ += ".part";
        std::filesystem::remove(partial_);
        file_.open(partial_, std::ios::binary | std::ios::trunc);
        write(gif_.begin());
    }

    ~GifVideo() override {
        if (finished_) return;
        file_.close();
        std::error_code ignored;
        std::filesystem::remove(partial_, ignored);
    }

    void add(std::span<const std::byte> rgba) override {
        std::vector<Rgba> pixels(rgba.size() / sizeof(Rgba));
        std::copy(rgba.begin(), rgba.end(), std::as_writable_bytes(std::span(pixels)).begin());
        write(gif_.add(pixels));
    }

    void finish() override {
        write(GifEncoder::end());
        file_.close();
        if (!file_) fail();
        std::filesystem::rename(partial_, path_);
        finished_ = true;
    }

private:
    void write(const std::vector<std::byte>& bytes) {
        file_.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file_) fail();
    }
    [[noreturn]] void fail() const { throw FileError("cannot write the GIF " + to_utf8(path_.filename())); }

    std::filesystem::path path_, partial_;
    GifEncoder gif_;
    std::ofstream file_;
    bool finished_ = false;
};

}  // namespace

std::unique_ptr<Video> create_video(const std::filesystem::path& path, const VideoFormat& format) {
    if (extension_of(path) == ".gif") return std::make_unique<GifVideo>(path, format);
    return create_mp4(path, format);
}

}  // namespace vxl::platform
