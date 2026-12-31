#include "shown_scene.hpp"

#include <utility>

namespace vxl {

std::vector<ShownScene::Placed> ShownScene::placed(const Document& doc, std::span<const Instance> instances) {
    std::vector<Placed> out;
    for (const Instance& i : instances)
        if (i.visible) out.push_back({i, doc.models[static_cast<size_t>(i.model)]});
    return out;
}

void ShownScene::show_palette(const Palette& palette) {
    if (palette_ == palette) return;
    palette_ = palette;
    renderer_.set_palette(palette);
}

void ShownScene::show_objects(const Editor& editor) {
    if (objects_revision_ == editor.revision()) return;
    // Recorded first, so a scene that cannot be shown reports its error once.
    objects_revision_ = editor.revision();
    const Document& doc = editor.document();
    show_palette(doc.palette);
    const auto& active = editor.active();
    placement_ = active ? Placement{instance_bounds(doc, *active), active->transform.rotation} : Placement{};
    renderer_.set_model(active && active->visible ? doc.models[static_cast<size_t>(active->model)] : nullptr, editor.selection());
    std::vector<Placed> others = placed(doc, editor.others());
    if (others == others_) return;
    others_ = std::move(others);
    renderer_.set_surroundings(brickmap_of_instances(doc, editor.others()));
}

bool ShownScene::show_picture(const Editor& editor, int frame) {
    if (picture_revision_ != editor.revision() || picture_frame_ != frame) {
        picture_revision_ = editor.revision();
        picture_frame_ = frame;
        show_picture(editor.document(), frame);
    }
    return ready_;
}

void ShownScene::show_picture(const Document& doc, int frame) {
    show_palette(doc.palette);
    const std::vector<Instance> instances = flatten(doc, frame);
    Traced now{placed(doc, instances), doc.materials};
    if (now == traced_) return;
    const bool same_voxels = ready_ && traced_ && traced_->objects == now.objects;
    traced_ = std::move(now);
    if (same_voxels && renderer_.set_materials(*doc.materials)) return;
    ready_ = false;
    renderer_.set_scene(brickmap_of_instances(doc, instances), *doc.materials);
    ready_ = true;
}

void ShownScene::try_again() {
    if (!ready_) traced_.reset();
}

void ShownScene::forget_all() {
    objects_revision_ = picture_revision_ = -1;
    others_.reset();
    traced_.reset();
    palette_.reset();
    ready_ = false;
}

}  // namespace vxl
