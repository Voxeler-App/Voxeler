#pragma once

#include <cstddef>

namespace vxl {

// stb_image asks for more memory for as long as the data of a PNG goes on, which can be a thousand times the size of the file.
// So much it gets at once, on this thread.
extern thread_local size_t largest_growth;
void* grown(void* memory, size_t size);

}  // namespace vxl
