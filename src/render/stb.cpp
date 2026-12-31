#include <cstdlib>

#include "stb_growth.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_HDR
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 16384
#define STBI_MALLOC(size) std::malloc(size)
#define STBI_REALLOC(memory, size) vxl::grown(memory, size)
#define STBI_FREE(memory) std::free(memory)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

namespace vxl {

thread_local size_t largest_growth = 0;

void* grown(void* memory, size_t size) { return size <= largest_growth ? std::realloc(memory, size) : nullptr; }

}  // namespace vxl
