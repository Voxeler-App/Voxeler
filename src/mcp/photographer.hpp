#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "core/colors.hpp"
#include "core/stop.hpp"
#include "format/document.hpp"
#include "render/renderer.hpp"

namespace vxl::mcp {

struct Shot {
    int frame = 0;
    std::optional<int> object;  // fills the picture. All that is visible without one
    float yaw = 0.0f, pitch = 0.0f;  // of the camera, in radians
    float zoom = 1.0f;               // 1 fits everything. Above it, the middle is shown that much larger
    int width = 0, height = 0;
    int samples = 0;  // 0 draws the plain view of the editor, without light
};
struct Photo {
    std::vector<std::byte> png;
    int samples = 0;  // fewer than asked for when it took too long
};

// Takes pictures without a window. The graphics chip is only asked for with the first one.
class Photographer {
public:
    Photo take(const Document& doc, const Shot& shot);

    // One picture of each scene, all from the same place, which is as close as all voxels of each of them fit. Takes as long as it needs. Throws Stopped.
    std::vector<Image> take_alike(const std::vector<Document>& docs, const Shot& shot, const StopFlag& stop);

    // Rendered pictures from all around, starting with `first`, however long they take. Throws Stopped.
    struct Turn {
        Shot first;
        std::vector<int> frames;                                    // of the animation, one for each picture
        std::function<void(double)> on_progress;                    // with the share that is done
        std::function<void(std::span<const std::byte>)> on_picture;  // with its red, green, blue and alpha, top row first
    };
    void go_around(const Document& doc, const Turn& turn, const StopFlag& stop);

private:
    struct Studio {
        std::unique_ptr<gpu::Device> device;
        Renderer renderer;
    };
    template <typename Work>
    auto in_studio(const Work& work);

    std::optional<Studio> studio_;
};

}  // namespace vxl::mcp
