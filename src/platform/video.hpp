#pragma once

#include "platform.hpp"

namespace vxl::platform {

// A GIF when the name ends in .gif, else an MP4 file.
std::unique_ptr<Video> create_video(const std::filesystem::path& path, const VideoFormat& format);
// With the system's own encoder.
std::unique_ptr<Video> create_mp4(const std::filesystem::path& path, const VideoFormat& format);

}  // namespace vxl::platform
