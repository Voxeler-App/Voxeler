// voxeler_shot <file.vox> <out.png> <edit|render> [samples] [width] [height] [sky.hdr] [_type._key=value ...]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/scene.hpp"
#include "core/vox_io.hpp"
#include "core/vxlr_io.hpp"
#include "render/image_io.hpp"
#include "render/renderer.hpp"

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: voxeler_shot <file.vox> <out.png> <edit|render> [samples] [width] [height] [sky.hdr] [_type._key=value ...]\n");
        return 2;
    }
    const auto number = [&](int i, int missing) { return argc > i ? std::atoi(argv[i]) : missing; };
    const std::string mode = argv[3];
    const int samples = number(4, 64), width = number(5, 960), height = number(6, 640);
    try {
        vxl::Document doc = vxl::read_scene(vxl::read_file(argv[1]));
        std::string sky;
        for (int i = 7; i < argc; ++i) {
            const std::string word = argv[i];
            const size_t dot = word.find('.'), equals = word.find('=');
            if (equals == std::string::npos) sky = word;
            else if (dot < equals) {
                const std::string type = word.substr(0, dot);
                auto it = std::find_if(doc.render_objects.begin(), doc.render_objects.end(), [&](const vxl::Dict& d) { return d.contains("_type") && d.at("_type") == type; });
                if (it == doc.render_objects.end()) it = doc.render_objects.insert(it, {{"_type", type}});
                (*it)[word.substr(dot + 1, equals - dot - 1)] = word.substr(equals + 1);
            }
        }
        const auto device = vxl::gpu::create_offscreen_device();
        vxl::Renderer renderer(*device, vxl::gpu::Format::RGBA8);
        const vxl::BrickMap map = vxl::brickmap_of_instances(doc, vxl::flatten(doc, 0));
        renderer.set_palette(doc.palette);
        vxl::Vec3i low = map.origin, high = map.origin + map.bricks * vxl::kBrickSize;
        const vxl::RenderSettings settings = vxl::render_settings_from(doc.render_objects);
        vxl::Camera camera = vxl::framed({}, vxl::to_float(low), vxl::to_float(high));
        const auto target = device->create_texture({{width, height, 1}, vxl::gpu::Format::RGBA8, false, true});
        if (!sky.empty()) renderer.set_sky_image(vxl::read_hdr(sky));
        const auto start = std::chrono::steady_clock::now();
        if (mode == "edit") {
            renderer.set_surroundings(map);
            for (int i = 0; i < samples; ++i) {
                renderer.draw_edit_view(target, camera, {{low, high}, {}}, {});
                device->submit();
            }
        } else {
            renderer.set_scene(map, *doc.materials);
            vxl::Picture picture = renderer.create_picture(width, height);
            for (int i = 0; i < samples; ++i) {
                renderer.add_sample(picture, camera, settings);
                device->submit();
            }
            renderer.draw_picture(target, picture, settings, true, vxl::Transparency::Keep);
        }
        const auto pixels = device->read_back(target);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        vxl::write_file(argv[2], vxl::png_bytes(width, height, pixels));
        std::printf("%s: %d frames, %.2f ms per frame\n", argv[2], samples, ms / samples);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
