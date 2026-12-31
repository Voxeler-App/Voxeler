#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vxl {

// The parts of an MP4 file with one H.264 video. The file is mp4_start(), all images one after the other, then mp4_index().
struct Mp4Video {
    int width = 0, height = 0, images_per_second = 0;
    std::vector<std::byte> sequence, picture;  // the encoder's parameter sets
    std::vector<uint32_t> sizes;               // of each image, in bytes
    std::vector<uint32_t> keys;                // images that need no other one, counted from 0
};

std::vector<std::byte> mp4_start();
// To be written over the bytes at kMp4SizePlace, once all images are there.
inline constexpr uint64_t kMp4SizePlace = 32;
std::vector<std::byte> mp4_size(uint64_t bytes_of_images);
std::vector<std::byte> mp4_index(const Mp4Video& video);

// The units of an H.264 stream, without the codes between them.
std::vector<std::span<const std::byte>> h264_units(std::span<const std::byte> stream);
// Adds to a sequence parameter set without such notes that colors are BT.709, or players guess from the size of the video.
std::vector<std::byte> with_bt709(std::span<const std::byte> sequence);

}  // namespace vxl
