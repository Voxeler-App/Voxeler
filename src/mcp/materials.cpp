#include "materials.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "core/colors.hpp"
#include "core/material.hpp"
#include "schema.hpp"

namespace vxl::mcp {
namespace {

template <typename... Kinds>
constexpr unsigned any_of(Kinds... kinds) {
    return ((1u << static_cast<unsigned>(kinds)) | ...);
}

struct Quality {
    const char* name;
    float Material::* value;
    double low, high;
    unsigned kinds;  // that have it
    const char* about;
};
constexpr std::array<Quality, 7> kQualities{{
    {"roughness", &Material::roughness, 0.0, 1.0, any_of(MaterialKind::Metal, MaterialKind::Glass, MaterialKind::Plastic, MaterialKind::Wax), "All but matte and light: 0 is a mirror"},
    {"metalness", &Material::metalness, 0.0, 1.0, any_of(MaterialKind::Metal), "Metal: share of metallic reflection"},
    {"transparency", &Material::transparency, 0.0, 1.0, any_of(MaterialKind::Glass), "Glass: share of light that passes"},
    {"density", &Material::density, 0.0, 1.0, any_of(MaterialKind::Glass, MaterialKind::Wax), "Glass: how much it tints. Wax: how soon light turns inside"},
    {"refraction", &Material::refraction, 1.0, 3.0, any_of(MaterialKind::Glass, MaterialKind::Plastic, MaterialKind::Wax), "Glass, plastic and wax: index of refraction"},
    {"emission", &Material::emission, 0.0, 1.0, any_of(MaterialKind::Emissive), "Light: how strong"},
    {"power", &Material::power, 0.0, 4.0, any_of(MaterialKind::Emissive), "Light: each step is four times as bright"},
}};

bool has(MaterialKind kind, const Quality& quality) { return (quality.kinds & any_of(kind)) != 0; }

std::string name_of(const ReadyMaterial& ready) {
    std::string name = ready.name;
    name[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[0])));
    return name;
}
std::string name_of(MaterialKind kind) {
    return name_of(*std::find_if(kReadyMaterials.begin(), kReadyMaterials.end(), [&](const ReadyMaterial& r) { return r.material.kind == kind; }));
}

std::string text_of(Rgba c) {
    std::array<char, 8> out{};
    std::snprintf(out.data(), out.size(), "#%02x%02x%02x", static_cast<unsigned>(c.r), static_cast<unsigned>(c.g), static_cast<unsigned>(c.b));
    return out.data();
}
Rgba rgba_in(const std::string& text) {
    if (text.size() != 7 || text[0] != '#' || !std::all_of(text.begin() + 1, text.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) throw InvalidArgument("rgb must look like #c08040, not " + text);
    const unsigned long all = std::strtoul(text.c_str() + 1, nullptr, 16);
    return {static_cast<uint8_t>(all >> 16), static_cast<uint8_t>(all >> 8 & 0xff), static_cast<uint8_t>(all & 0xff), 255};
}

Json facts_of(size_t color, const Material& m) {
    Json out = Json::Members{{"color", color}, {"material", name_of(m.kind)}};
    for (const Quality& q : kQualities)
        if (has(m.kind, q)) out.set(q.name, m.*q.value);
    return out;
}

Material changed(Material m, const Json& change) {
    if (const Json* name = change.find("material")) m = std::find_if(kReadyMaterials.begin(), kReadyMaterials.end(), [&](const ReadyMaterial& r) { return name_of(r) == name->text(); })->material;
    for (const Quality& q : kQualities) {
        const Json* value = change.find(q.name);
        if (!value) continue;
        if (!has(m.kind, q)) throw InvalidArgument("color " + change.at("color").kind() + " is " + name_of(m.kind) + ", which has no " + q.name);
        m.*q.value = static_cast<float>(value->number());
    }
    return m;
}

}  // namespace

Json palette_facts(const Document& doc) {
    const std::array<bool, 256> used = used_colors(doc);
    Json::List rgb, in_use, materials;
    for (size_t i = 1; i < 256; ++i) {
        rgb.push_back(text_of(doc.palette[i]));
        if (used[i]) in_use.push_back(i);
        if (const Material m = material_from((*doc.materials)[i]); m.kind != MaterialKind::Diffuse) materials.push_back(facts_of(i, m));
    }
    return Json::Members{{"rgb_from_color_1", std::move(rgb)}, {"used", std::move(in_use)}, {"not_matte", std::move(materials)}};
}

Json color_change_schema() {
    std::vector<std::string> names;
    for (const ReadyMaterial& r : kReadyMaterials) names.push_back(name_of(r));
    Json::Members out{{"color", whole_schema(1, 255, "Which palette color")},
                      {"rgb", text_schema(7, "Like #c08040")},
                      {"material", choice_schema(names, "Starts from the usual values of this material. Without it, the numbers below change the one it has")}};
    for (const Quality& q : kQualities) out.emplace(q.name, number_schema(q.low, q.high, q.about));
    return object_schema(std::move(out), {"color"});
}

Document with_color_changes(Document doc, const Json& changes) {
    Materials materials = *doc.materials;
    for (const Json& change : changes.list()) {
        const auto color = static_cast<size_t>(change.at("color").whole());
        const Json* rgb = change.find("rgb");
        if (rgb) doc.palette[color] = rgba_in(rgb->text());
        const size_t rest = change.members().size() - (rgb ? 2 : 1);
        if (!rgb && rest == 0) throw InvalidArgument("say what to change about color " + std::to_string(color));
        if (rest > 0) materials[color] = with_material(materials[color], changed(material_from(materials[color]), change));
    }
    doc.materials = std::make_shared<Materials>(std::move(materials));
    return doc;
}

}  // namespace vxl::mcp
