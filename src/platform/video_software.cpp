#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "core/errors.hpp"
#include "core/mp4.hpp"
#include "minih264e.h"
#include "partial_file.hpp"
#include "video.hpp"

namespace vxl::platform {
namespace {

constexpr int kQuality = 20;             // from 10, the best, to 51
constexpr int kMostBlocks = 36864;       // of 16x16 pixels, by the H.264 standard
constexpr std::byte kSequence{7}, kPicture{8}, kKeyImage{5};

struct alignas(64) CacheLine {
    std::array<unsigned char, 64> bytes;
};

std::vector<CacheLine> memory(int bytes) { return std::vector<CacheLine>(static_cast<size_t>(bytes) / sizeof(CacheLine) + 1); }

int whole_blocks(int pixels) { return (pixels + 15) / 16 * 16; }

unsigned char rounded(float value) { return static_cast<unsigned char>(std::lround(value)); }

class SoftwareVideo final : public Video {
public:
    SoftwareVideo(const std::filesystem::path& path, const VideoFormat& format) : file_(path), format_(format), stride_(whole_blocks(format.width)), rows_(whole_blocks(format.height)) {
        if (stride_ / 16 * (rows_ / 16) > kMostBlocks) throw InvalidArgument("a video can have at most 4096 x 2304 pixels");
        H264E_create_param_t setup{};
        setup.width = format.width;
        setup.height = format.height;
        setup.gop = format.images_per_second;
        setup.const_input_flag = 1;
        int state = 0, scratch = 0;
        check(H264E_sizeof(&setup, &state, &scratch));
        state_ = memory(state);
        scratch_ = memory(scratch);
        check(H264E_init(encoder(), &setup));
        planes_ = {memory(stride_ * rows_), memory(stride_ * rows_ / 4), memory(stride_ * rows_ / 4)};
        video_.width = format.width;
        video_.height = format.height;
        video_.images_per_second = format.images_per_second;
        file_.write(mp4_start());
    }

    void add(std::span<const std::byte> rgba) override {
        if (rgba.size() != static_cast<size_t>(format_.width) * static_cast<size_t>(format_.height) * 4) throw InvalidArgument("a video image has the wrong size");
        convert(rgba);
        H264E_run_param_t run{};
        run.qp_min = run.qp_max = kQuality;
        H264E_io_yuv_t image{{plane(0), plane(1), plane(2)}, {stride_, stride_ / 2, stride_ / 2}};
        unsigned char* coded = nullptr;
        int size = 0;
        check(H264E_encode(encoder(), reinterpret_cast<H264E_scratch_t*>(scratch_.data()), &run, &image, &coded, &size));
        write(std::as_bytes(std::span(coded, static_cast<size_t>(size))));
    }

    void finish() override {
        file_.write(mp4_index(video_));
        file_.overwrite(kMp4SizePlace, mp4_size(bytes_));
        file_.finish();
    }

private:
    static void check(int status) {
        if (status != H264E_STATUS_SUCCESS) throw FileError("the video encoder stopped with code " + std::to_string(status));
    }

    H264E_persist_t* encoder() { return reinterpret_cast<H264E_persist_t*>(state_.data()); }
    unsigned char* plane(size_t i) { return planes_[i].data()->bytes.data(); }

    // To BT.709 brightness for each pixel and color for each four. The encoder works in whole blocks, so the last pixels are repeated.
    void convert(std::span<const std::byte> rgba) {
        const auto channel = [&](int x, int y, size_t c) {
            const size_t pixel = static_cast<size_t>(std::min(y, format_.height - 1)) * static_cast<size_t>(format_.width) + static_cast<size_t>(std::min(x, format_.width - 1));
            return std::to_integer<int>(rgba[pixel * 4 + c]);
        };
        unsigned char *light = plane(0), *blue = plane(1), *red = plane(2);
        for (int y = 0; y < rows_; ++y)
            for (int x = 0; x < stride_; ++x)
                *light++ = rounded(16.0f + 219.0f / 255.0f * (0.2126f * static_cast<float>(channel(x, y, 0)) + 0.7152f * static_cast<float>(channel(x, y, 1)) + 0.0722f * static_cast<float>(channel(x, y, 2))));
        for (int y = 0; y < rows_; y += 2)
            for (int x = 0; x < stride_; x += 2) {
                std::array<float, 3> mean{};
                for (size_t c = 0; c < 3; ++c) mean[c] = static_cast<float>(channel(x, y, c) + channel(x + 1, y, c) + channel(x, y + 1, c) + channel(x + 1, y + 1, c)) / 4.0f;
                const float gray = 0.2126f * mean[0] + 0.7152f * mean[1] + 0.0722f * mean[2];
                *blue++ = rounded(128.0f + 224.0f / 255.0f * (mean[2] - gray) / 1.8556f);
                *red++ = rounded(128.0f + 224.0f / 255.0f * (mean[0] - gray) / 1.5748f);
            }
    }

    void write(std::span<const std::byte> coded) {
        uint32_t size = 0;
        for (const std::span<const std::byte> unit : h264_units(coded)) {
            const std::byte kind = unit.front() & std::byte{31};
            if (kind == kSequence) {
                video_.sequence = with_bt709(unit);
            } else if (kind == kPicture) {
                video_.picture.assign(unit.begin(), unit.end());
            } else {
                if (kind == kKeyImage && size == 0) video_.keys.push_back(static_cast<uint32_t>(video_.sizes.size()));
                const auto bytes = static_cast<uint32_t>(unit.size());
                file_.write(std::array{static_cast<std::byte>(bytes >> 24), static_cast<std::byte>(bytes >> 16), static_cast<std::byte>(bytes >> 8), static_cast<std::byte>(bytes)});
                file_.write(unit);
                size += bytes + 4;
            }
        }
        video_.sizes.push_back(size);
        bytes_ += size;
    }

    PartialFile file_;
    VideoFormat format_;
    int stride_, rows_;
    std::vector<CacheLine> state_, scratch_;
    std::array<std::vector<CacheLine>, 3> planes_;
    Mp4Video video_;
    uint64_t bytes_ = 0;
};

}  // namespace

std::unique_ptr<Video> create_mp4(const std::filesystem::path& path, const VideoFormat& format) { return std::make_unique<SoftwareVideo>(path, format); }

}  // namespace vxl::platform
