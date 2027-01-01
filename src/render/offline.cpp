#include "offline.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/scene.hpp"
#include "core/vox_io.hpp"
#include "generated/cycles_py.hpp"
#include "generated/luxcore_py.hpp"
#include "generated/mitsuba_py.hpp"
#include "generated/voxeler_scene_py.hpp"
#include "image_io.hpp"
#include "renderer_parts.hpp"

namespace vxl {
namespace {

#ifdef __APPLE__
constexpr const char *kCycles = "Part of Blender, under the GPL. Needs macOS 13.", *kLuxCore = "Under the Apache licence. Needs macOS 14.", *kMitsuba = "Under the BSD licence.";
#else
constexpr const char *kCycles = "Part of Blender, under the GPL.", *kLuxCore = "Under the Apache licence.", *kMitsuba = "Under the BSD licence. Needs an NVIDIA graphics card or the LLVM library.";
#endif

constexpr float kGap = 1e-3f;  // between bodies that touch
constexpr const char* kKinds[] = {"matte", "metal", "glass", "light", "plastic", "wax"};

std::array<Body, 256> bodies_of(const Materials& materials) {
    std::array<Body, 256> out{};
    for (size_t i = 1; i < 256; ++i) {
        const MaterialKind kind = material_from(materials[i]).kind;
        out[i] = kind == MaterialKind::Glass ? Body::Clear : (kind == MaterialKind::Wax ? Body::Cloudy : Body::Solid);
    }
    return out;
}

std::vector<OfflinePart> parts_of(const BrickMap& map, const Palette& palette, const Materials& materials) {
    const SceneFaces faces = faces_of(map, bodies_of(materials));
    std::array<std::vector<std::array<Vec3f, 4>>, 256> by_color;
    const auto add = [&](const std::vector<Quad>& quads, float inward) {
        for (const Quad& q : quads) {
            std::array<Vec3f, 4> f;
            for (size_t i = 0; i < 4; ++i) f[i] = to_float(q.corners[i]) - to_float(q.normal) * inward;
            by_color[q.color].push_back(f);
        }
    };
    add(faces.open, 0.0f);
    add(faces.touching, kGap);
    std::vector<OfflinePart> parts;
    for (size_t i = 1; i < 256; ++i) {
        if (by_color[i].empty()) continue;
        const Rgba c = palette[i];
        parts.push_back({material_from(materials[i]), linear(Vec3f{static_cast<float>(c.r), static_cast<float>(c.g), static_cast<float>(c.b)} / 255.0f), std::move(by_color[i])});
    }
    return parts;
}

// Turned and mirrored into the layout of OfflineScene::sky.
SkyImage laid_out(const SkyImage& image, float turn, Vec3f scale) {
    SkyImage out{image.width, image.height, std::vector<float>(image.rgb.size())};
    const auto w = static_cast<size_t>(image.width);
    for (size_t x = 0; x < w; ++x) {
        const float azimuth = 0.5f - (static_cast<float>(x) + 0.5f) / static_cast<float>(w), u = azimuth + turn;
        const size_t from = std::min(static_cast<size_t>((u - std::floor(u)) * static_cast<float>(w)), w - 1);
        for (size_t y = 0; y < static_cast<size_t>(image.height); ++y)
            for (int c = 0; c < 3; ++c) out.rgb[(y * w + x) * 3 + static_cast<size_t>(c)] = image.rgb[(y * w + from) * 3 + static_cast<size_t>(c)] * scale[c];
    }
    return out;
}

class Json {
public:
    Json& open(std::string_view name, char bracket) {
        key(name);
        text_ += bracket;
        first_ = true;
        return *this;
    }
    Json& close(char bracket) {
        text_ += bracket;
        first_ = false;
        return *this;
    }
    // Only for words without quotes or backslashes.
    Json& word(std::string_view name, std::string_view value) { return raw(name, "\"" + std::string(value) + "\""); }
    Json& flag(std::string_view name, bool value) { return raw(name, value ? "true" : "false"); }
    Json& number(std::string_view name, double value) {
        if (!std::isfinite(value)) throw InvalidArgument("a setting is too large for other renderers: " + std::string(name));
        std::array<char, 32> digits{};
        const int length = std::snprintf(digits.data(), digits.size(), "%.9g", value);
        return raw(name, {digits.data(), static_cast<size_t>(length)});
    }
    Json& vector(std::string_view name, Vec3f v) { return open(name, '[').number({}, v.x).number({}, v.y).number({}, v.z).close(']'); }
    const std::string& text() const { return text_; }

private:
    void key(std::string_view name) {
        if (!first_) text_ += ',';
        first_ = false;
        if (!name.empty()) text_ += "\"" + std::string(name) + "\":";
    }
    Json& raw(std::string_view name, std::string_view value) {
        key(name);
        text_ += value;
        return *this;
    }

    std::string text_;
    bool first_ = true;
};

std::string json_of(const OfflineScene& scene) {
    const RenderSettings& s = scene.settings;
    const Camera& c = scene.shot.camera;
    Json j;
    j.open({}, '{');
    j.number("width", scene.shot.width).number("height", scene.shot.height).number("samples", scene.shot.samples).flag("denoise", scene.shot.denoise);
    j.number("bounces", s.bounces).number("scatter_bounces", s.scatter_bounces).flag("open_sky", s.backdrop == Backdrop::Sky);
    j.vector("center", scene.center).number("size", scene.size);
    j.open("camera", '{').word("kind", c.projection == Projection::Panorama ? "panorama" : (scene.view.orthographic ? "parallel" : "perspective"));
    j.vector("eye", scene.view.eye).vector("right", scene.view.right).vector("up", scene.view.up).vector("forward", scene.view.forward);
    j.number("lens", s.aperture).number("focus", scene.view.distance).number("blades", s.blades).number("blade_turn", s.blade_rotation * 2.0f * std::numbers::pi_v<float>).close('}');
    if (s.sun_intensity > 0.0f) j.open("sun", '{').vector("toward", sun_direction(s)).vector("light", sunlight_of(s)).number("radius", sun_radius(s)).close('}');
    j.open("sky", '{');
    if (scene.sky) j.word("image", "sky.hdr");
    else j.vector("light", sky_scale(s));
    j.close('}');
    if (s.ground) j.open("ground", '{').vector("color", linear(s.ground_color)).number("height", scene.ground).flag("shown", s.backdrop != Backdrop::Transparent).close('}');
    if (s.fog > 0.0f)
        j.open("fog", '{').vector("color", s.fog_color).number("density", fog_density(s, scene.size)).number("height", s.fog_height * scene.size).number("forward", s.fog_forward).number("ground", scene.ground).close('}');
    j.open("parts", '[');
    for (const OfflinePart& p : scene.parts) {
        const Material& m = p.material;
        j.open({}, '{').word("kind", kKinds[static_cast<size_t>(m.kind)]).number("faces", static_cast<double>(p.faces.size())).vector("color", p.color);
        j.number("roughness", m.roughness).number("metalness", m.metalness).number("refraction", std::max(m.refraction, 1.0f)).number("clarity", m.transparency);
        j.number("extinction", extinction_of(m)).number("light", radiance_of(m)).close('}');
    }
    return j.close(']').close('}').text();
}

std::vector<float> read_floats(const std::filesystem::path& path, size_t count) {
    static_assert(std::endian::native == std::endian::little);
    const std::vector<std::byte> bytes = read_file(path);
    std::vector<float> out(count);
    const std::span<std::byte> to = std::as_writable_bytes(std::span(out));
    if (bytes.size() != to.size()) throw ImportError(to_utf8(path) + " has the wrong size");
    std::copy(bytes.begin(), bytes.end(), to.begin());
    for (float& v : out)
        if (!std::isfinite(v)) v = 0.0f;
    return out;
}

}  // namespace

OfflineScene offline_scene(const Document& doc, int frame, const OfflineShot& shot, const RenderSettings& settings, const std::optional<SkyImage>& sky) {
    const BrickMap map = brickmap_of_instances(doc, flatten(doc, frame));
    const Vec3f extent = to_float(map.bricks * kBrickSize), low = to_float(map.origin);
    OfflineScene out{shot, settings, {}, parts_of(map, doc.palette, *doc.materials), low + extent * 0.5f, length(extent), low.z, std::nullopt};
    if (settings.sky == SkyKind::Image && !sky) out.settings.sky = SkyKind::Uniform;
    if (settings.sky == SkyKind::Atmosphere) out.sky = laid_out(sky_of(atmosphere_of(settings)), sky_turn(settings), sky_scale(settings));
    if (settings.sky == SkyKind::Image && sky) out.sky = laid_out(*sky, sky_turn(settings), sky_scale(settings));
    const float aspect = static_cast<float>(shot.width) / static_cast<float>(shot.height);
    out.view = shot.camera.projection == Projection::Panorama ? panorama_frame(shot.camera) : camera_frame(shot.camera, aspect);
    if (out.view.orthographic) {
        // Far enough back to see everything, and no further, to keep numbers precise.
        out.view.distance = length(out.center - shot.camera.target) + out.size;
        out.view.eye = shot.camera.target - out.view.forward * out.view.distance;
    }
    return out;
}

LightImage read_light(const std::filesystem::path& folder, int width, int height) {
    const size_t texels = static_cast<size_t>(width) * static_cast<size_t>(height);
    LightImage image{width, height, read_floats(folder / kPictureFile, texels * 4), {}};
    if (std::filesystem::exists(folder / kNoiseFile)) image.noise = read_floats(folder / kNoiseFile, texels);
    return image;
}

std::optional<Vec3f> backdrop_light(const OfflineScene& scene) { return backdrop_light(scene.settings, scene.sky ? plain_sky_like(*scene.sky) : sky_scale(scene.settings)); }

LightImage before_backdrop(LightImage image, std::optional<Vec3f> behind) {
    if (!behind) return image;
    for (size_t i = 0; i < image.rgba.size(); i += 4) {
        const float open = 1.0f - std::clamp(image.rgba[i + 3], 0.0f, 1.0f);
        for (size_t c = 0; c < 3; ++c) image.rgba[i + c] += open * (*behind)[static_cast<int>(c)];
        image.rgba[i + 3] = 1.0f;
    }
    return image;
}

std::span<const OfflineEngine> offline_engines() {
    static constexpr OfflineEngine kEngines[] = {
        {"Cycles", "cycles", kCycles, "Lines and the sun's disk are left out.", cycles_py},
        {"LuxCore", "luxcore", kLuxCore, "Fog, lines, the sun's disk, the shape of the lens and the shine of wax are left out.", luxcore_py},
        {"Mitsuba", "mitsuba", kMitsuba, "Fog, lines, the sun's disk and the shape of the lens are left out. No panoramas.", mitsuba_py},
    };
    return kEngines;
}

std::vector<std::string> write_job(const OfflineEngine& engine, const OfflineScene& scene, const std::filesystem::path& folder, const std::filesystem::path& renderers) {
    std::vector<Vec3f> corners;
    for (const OfflinePart& p : scene.parts)
        for (const auto& f : p.faces) corners.insert(corners.end(), f.begin(), f.end());
    write_file(folder / "corners.raw", std::as_bytes(std::span(corners)));
    if (scene.sky) write_file(folder / "sky.hdr", hdr_bytes(*scene.sky));
    write_text(folder / "scene.json", json_of(scene));
    write_text(folder / "voxeler_scene.py", voxeler_scene_py);
    write_text(folder / "render.py", engine.script);
    // The user's own Python settings and packages stay out, and nothing is written into the app.
    return {to_utf8(renderers / kPythonPart / "bin/python3"), "-E", "-s", "-B", to_utf8(folder / "render.py"), to_utf8(renderers / engine.part), to_utf8(folder)};
}

std::optional<OfflineProgress> progress_in(std::string_view line) {
    constexpr std::string_view kDone = "@done ", kDoing = "@doing ";
    if (line.starts_with(kDoing)) return OfflineProgress{0.0f, std::string(line.substr(kDoing.size()))};
    if (!line.starts_with(kDone)) return std::nullopt;
    const std::string share(line.substr(kDone.size()));
    char* end = nullptr;
    const float done = std::strtof(share.c_str(), &end);
    if (end == share.c_str() || !std::isfinite(done)) return std::nullopt;
    return OfflineProgress{std::clamp(done, 0.0f, 1.0f), {}};
}

}  // namespace vxl
