#pragma once

#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "editor.hpp"
#include "render/renderer.hpp"

namespace vxl {

// Keeps the scene on the GPU like the document, and skips work when nothing visible changed.
class ShownScene {
public:
    explicit ShownScene(Renderer& renderer) : renderer_(renderer) {}

    // For the Sculpt page. The edited object has bricks of its own, so a stroke never rebuilds the rest of the scene.
    void show_objects(const Editor& editor);
    // Of the edited object.
    const Placement& placement() const { return placement_; }

    // For pictures. False when this document could not be shown before, which was reported then.
    bool show_picture(const Editor& editor, int frame);
    void show_picture(const Document& doc, int frame);
    // The next picture shows the scene of the editor, whatever the last one showed.
    void leave_picture() { picture_revision_ = -1; }
    // Tries a scene again that could not be shown.
    void try_again();

    // After a failure of the device.
    void forget_all();

private:
    struct Placed {
        Instance instance;
        ModelPtr model;
        friend bool operator==(const Placed&, const Placed&) = default;
    };
    struct Traced {
        std::vector<Placed> objects;
        std::shared_ptr<const Materials> materials;
        friend bool operator==(const Traced& a, const Traced& b) { return a.objects == b.objects && (a.materials == b.materials || *a.materials == *b.materials); }
    };
    static std::vector<Placed> placed(const Document& doc, std::span<const Instance> instances);
    void show_palette(const Palette& palette);

    Renderer& renderer_;
    int objects_revision_ = -1, picture_revision_ = -1, picture_frame_ = 0;
    std::optional<std::vector<Placed>> others_;
    std::optional<Traced> traced_;
    bool ready_ = false;  // not when it was too large, for example
    std::optional<Palette> palette_;
    Placement placement_;
};

}  // namespace vxl
