#pragma once

#include "platform.hpp"

namespace vxl::platform {

// Writes an MP4 file with the system's own encoder.
std::unique_ptr<Video> create_video(const std::filesystem::path& path, const VideoFormat& format);

}  // namespace vxl::platform
