#version 450
#extension GL_GOOGLE_include_directive : require
#include "mean_light.glsl"
#include "traverse.glsl"

layout(set = 0, binding = 0) uniform usampler3D brick_index;
layout(set = 0, binding = 1) uniform usampler3D brick_atlas;

layout(set = 0, binding = 2) uniform sampler2D palette;
layout(set = 0, binding = 3) uniform sampler2D materials;  // row 0: kind, roughness, metalness, refraction; row 1: transparency, extinction, radiance
layout(set = 0, binding = 4) uniform sampler2D emitters;   // xyz: cell of a light-emitting voxel
layout(set = 0, binding = 5) uniform sampler2D sky_image;  // rgb: radiance, a: density per texel
layout(set = 0, binding = 6) uniform usampler2D sky_columns;  // bits of the light up to and with this texel, as a share of its row
layout(set = 0, binding = 7) uniform sampler2D previous_color;
layout(set = 0, binding = 8) uniform sampler2D previous_albedo;
layout(set = 0, binding = 9) uniform sampler2D previous_normal;
layout(set = 0, binding = 10) uniform usampler2D sky_rows;  // the same for whole rows, as a share of the sky
layout(set = 0, binding = 11) uniform sampler2D noisy;  // see noise.frag
layout(set = 1, binding = 0, std140) uniform Frame {
    vec4 eye;          // w: 0 perspective, 1 parallel, 2 panorama
    vec4 right;
    vec4 up;
    vec4 forward;
    vec4 resolution;   // xy pixels, z: lens radius, w: focus distance
    ivec4 bricks;      // w: bounces
    ivec4 counters;    // x: sample index, y: emitter count, z: 1 for a sky image, w: bits: 1 for ground, 2 for random samples, 4 to leave out what is not noisy
    vec4 sun;          // xyz direction, w: cosine of the angular radius
    vec4 sun_light;    // rgb irradiance
    vec4 sky_light;    // rgb, w: image rotation in turns
    vec4 ground;       // rgb
    vec4 fog;          // rgb: share scattered, w: density at the ground
    vec4 fog_shape;    // x: height over which it thins out, y: forward scattering, z: scatter limit, w: 1 to show the sun's disk
    vec4 backdrop;     // rgb radiance, w: 0 sky, 1 color, 2 transparent
    vec4 grid;         // rgb, w: line width, 0 for none
    vec4 edge;         // rgb, w: line width, 0 for none
    vec4 lens;         // x: blades, y: blade rotation in radians, z: grid spacing, w: empty distance in front of a parallel camera
};
layout(location = 0) out vec4 sum_color;   // a: squared luminance
layout(location = 1) out vec4 sum_albedo;  // a: coverage
layout(location = 2) out vec4 sum_normal;  // a: distance

const float PI = 3.14159265;
const float SPECULAR = -1.0;
const uint METAL = 1u, GLASS = 2u, EMISSIVE = 3u, PLASTIC = 4u, WAX = 5u, GROUND = 256u;
const int WAX_TURNS = 256;
const float BRIGHTEST = 24.0;  // of light by many bounces. More comes as lone bright dots
const float SMOOTH = 0.03;     // below this roughness, surfaces are mirrors

// Scrambled Sobol points (Burley 2020, "Practical Hash-based Owen Scrambling"): the samples of a pixel spread evenly over what they
// choose from, where random ones clump. Every choice has a scramble of its own.
uint pixel_seed, sample_index, choices;

uint mixed(uint x) {
    x ^= x >> 16u;
    x *= 0x21f0aaadu;
    x ^= x >> 15u;
    x *= 0x735a2d97u;
    return x ^ (x >> 15u);
}
// Scrambles from the lowest bit up.
uint scrambled(uint x, uint seed) {
    x += seed;
    x ^= x * 0x6c50b47cu;
    x ^= x * 0xb82f1e52u;
    x ^= x * 0xc7afe638u;
    return x ^ (x * 0x8d22f6e6u);
}
vec2 spread(uint seed) {
    uint a = bitfieldReverse(scrambled(bitfieldReverse(sample_index), seed)), b = a;
    b ^= (b >> 1u) & 0x55555555u;
    b ^= (b >> 2u) & 0x33333333u;
    b ^= (b >> 4u) & 0x0f0f0f0fu;
    b ^= (b >> 8u) & 0x00ff00ffu;
    b ^= b >> 16u;
    return vec2(bitfieldReverse(uvec2(scrambled(a, mixed(seed + 1u)), scrambled(b, mixed(seed + 2u)))) >> 8u) / 16777216.0;
}
vec4 random() {
    uint seed = mixed(pixel_seed + 0x9e3779b9u * ++choices);
    if ((counters.w & 2) != 0) {
        seed = mixed(seed + sample_index);
        return vec4(uvec4(seed, mixed(seed + 1u), mixed(seed + 2u), mixed(seed + 3u)) >> 8u) / 16777216.0;
    }
    return vec4(spread(seed), spread(mixed(seed + 3u)));
}

vec3 linear_color(uint index) { return pow(texelFetch(palette, ivec2(int(index), 0), 0).rgb, vec3(2.2)); }
vec4 material(uint index, int row) { return texelFetch(materials, ivec2(int(index), row), 0); }
bool is_kind(uint index, uint kind) { return index != 0u && uint(material(index, 0).x) == kind; }
float refraction_of(uint index) { return index == 0u ? 1.0 : material(index, 0).w; }

mat3 basis(vec3 n) {
    float s = n.z >= 0.0 ? 1.0 : -1.0;
    float a = -1.0 / (s + n.z);
    float b = n.x * n.y * a;
    return mat3(vec3(1.0 + s * n.x * n.x * a, s * b, -s * n.x), vec3(b, s + n.y * n.y * a, -n.y), n);
}

float power_weight(float a, float b) { return a * a / max(a * a + b * b, 1e-20); }

// Sky image: rows of constant elevation, z up.
vec2 image_uv(vec3 d) { return vec2(fract(atan(d.y, d.x) / (2.0 * PI) + sky_light.w), acos(clamp(d.z, -1.0, 1.0)) / PI); }

vec4 image_texel(vec3 d) {
    ivec2 size = textureSize(sky_image, 0);
    return texelFetch(sky_image, clamp(ivec2(image_uv(d) * vec2(size)), ivec2(0), size - 1), 0);
}

float image_pdf(vec3 d, float texel_density) {
    float sine = sqrt(max(1.0 - d.z * d.z, 1e-8));
    return texel_density / (2.0 * PI * PI * sine);
}

// The first texel of a row whose value reaches the target.
int first_reaching(usampler2D values, int row, float target) {
    int low = 0, high = textureSize(values, 0).x - 1;
    while (low < high) {
        int middle = (low + high) / 2;
        if (uintBitsToFloat(texelFetch(values, ivec2(middle, row), 0).r) < target) low = middle + 1;
        else high = middle;
    }
    return low;
}

vec3 smooth_image(vec3 d) {
    ivec2 size = textureSize(sky_image, 0);
    vec2 at = image_uv(d) * vec2(size) - 0.5;
    ivec2 low = ivec2(floor(at));
    vec2 f = at - vec2(low);
    vec3 total = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        ivec2 corner = ivec2(i & 1, i >> 1), p = low + corner;
        vec2 share = mix(1.0 - f, f, vec2(corner));
        total += share.x * share.y * texelFetch(sky_image, ivec2((p.x + size.x) % size.x, clamp(p.y, 0, size.y - 1)), 0).rgb;
    }
    return total;
}

// Light sampling assumes flat texels, so only rays it does not cover may blend them.
vec3 sky_radiance(vec3 d, bool blended) {
    if (counters.z != 1) return sky_light.rgb;
    return (blended ? smooth_image(d) : image_texel(d).rgb) * sky_light.rgb;
}

// Fog thins out exponentially with height and ends at the ground.
struct FogSpan {
    float start, end;  // part of the ray inside
    float density;     // at the start
};

FogSpan fog_span(vec3 origin, vec3 direction, float reach) {
    float start = origin.z < 0.0 ? (direction.z > 0.0 ? -origin.z / direction.z : reach) : 0.0;
    float end = direction.z < 0.0 ? min(reach, -origin.z / direction.z) : reach;
    return FogSpan(start, max(end, start), fog.w * exp(-(origin.z + direction.z * start) / fog_shape.x));
}

float fog_depth(vec3 origin, vec3 direction, float reach) {
    if (fog.w <= 0.0) return 0.0;
    FogSpan f = fog_span(origin, direction, reach);
    if (f.end <= f.start) return 0.0;
    float slope = direction.z / fog_shape.x, bend = slope * (f.end - f.start);
    if (abs(bend) < 1e-3) return f.density * (f.end - f.start) * (1.0 - 0.5 * bend);
    return (f.density - fog.w * exp(-(origin.z + direction.z * f.end) / fog_shape.x)) / slope;
}

// Distance at which the ray has passed the given optical depth. Only valid below fog_depth.
float fog_distance(vec3 origin, vec3 direction, float reach, float depth) {
    FogSpan f = fog_span(origin, direction, reach);
    float slope = direction.z / fog_shape.x, bend = depth * slope / max(f.density, 1e-30);
    if (abs(bend) < 1e-3) return f.start + depth / max(f.density, 1e-30) * (1.0 + 0.5 * bend);
    float height = -fog_shape.x * log(max(f.density - depth * slope, 1e-30) / fog.w);
    return clamp((height - origin.z) / direction.z, f.start, f.end);
}

// Share of light turned by an angle, over the sphere. Positive `g` keeps it going forward.
float phase(float cosine, float g) {
    float d = 1.0 + g * g - 2.0 * g * cosine;
    return (1.0 - g * g) / (4.0 * PI * d * sqrt(d));
}

float phase_cosine(float g, float u) {
    if (abs(g) < 1e-3) return 1.0 - 2.0 * u;
    float s = (1.0 - g * g) / (1.0 - g + 2.0 * g * u);
    return clamp((1.0 + g * g - s * s) / (2.0 * g), -1.0, 1.0);
}

struct Surface {
    vec3 point;
    vec3 normal;     // toward the ray
    ivec3 outside;   // cell the ray came from
    ivec3 inside;    // cell it hit
    uint color;      // palette index, GROUND, or 0 for air reached from inside glass
    float distance;
    bool in_grid;
};

// Stops after `reach`, in the cell it leaves in `cell`.
bool march_inside(vec3 origin, vec3 direction, inout ivec3 cell, uint medium, float reach, out Surface s) {
    vec3 inverse = 1.0 / direction, ahead = step(0.0, direction);
    ivec3 onward = ivec3(ahead) * 2 - 1, brick = ivec3(-1);
    uint entry = 0u;
    for (int i = most_steps(bricks.xyz); i > 0; --i) {
        vec3 exits = (vec3(cell) + ahead - origin) * inverse;
        float t = max(min(exits.x, min(exits.y, exits.z)), 0.0);
        if (t >= reach) return false;
        ivec3 crossed = nearest_axis(exits) * onward, next = cell + crossed;
        if ((next >> 3) != brick) {
            brick = next >> 3;
            entry = any(greaterThanEqual(uvec3(brick), uvec3(bricks.xyz))) ? 0u : texelFetch(brick_index, brick, 0).r;
        }
        uint color = (entry & OCCUPIED) == 0u ? 0u : texelFetch(brick_atlas, atlas_origin(entry) + (next & 7), 0).r;
        if (color != medium) {
            s = Surface(origin + direction * t, -vec3(crossed), cell, next, color, t, true);
            return true;
        }
        cell = next;
    }
    return false;
}

bool find_surface(vec3 origin, vec3 direction, ivec3 cell, bool has_cell, out Surface s) {
    Hit hit;
    bool found = has_cell ? march(brick_index, brick_atlas, origin, direction, cell, vec3(0.0), 0.0, bricks.xyz, hit) : trace(brick_index, brick_atlas, origin, direction, bricks.xyz, hit);
    if (found) s = Surface(origin + direction * hit.t, hit.normal, hit.cell + ivec3(hit.normal), hit.cell, hit.color, hit.t, true);
    // Rays that leave the underside of glass or wax on the ground start a rounding error above or below it.
    if ((counters.w & 1) != 0 && direction.z < 0.0 && origin.z > -1e-2) {
        float t = max(-origin.z / direction.z, 0.0);
        if (!found || t < s.distance) {
            s = Surface(vec3((origin + direction * t).xy, 0.0), vec3(0.0, 0.0, 1.0), ivec3(0), ivec3(0), GROUND, t, false);
            found = true;
        }
    }
    return found;
}

int visible_faces(vec3 from, vec3 cell) {
    vec3 d = abs(from - cell - 0.5);
    return int(d.x > 0.5) + int(d.y > 0.5) + int(d.z > 0.5);
}

float emitter_pdf(vec3 from, ivec3 cell, vec3 normal, float t, vec3 direction) {
    int faces = visible_faces(from, vec3(cell));
    float cosine = max(abs(dot(direction, normal)), 1e-4);
    return faces == 0 ? 0.0 : t * t / (cosine * float(faces) * float(counters.y));
}

// Trowbridge-Reitz, sampling only normals visible from `view` (surface space, z up).
vec3 visible_normal(vec3 view, float alpha, vec2 u) {
    vec3 v = normalize(vec3(alpha * view.xy, view.z));
    float phi = 2.0 * PI * u.x;
    float z = (1.0 - u.y) * (1.0 + v.z) - v.z;
    float sine = sqrt(clamp(1.0 - z * z, 0.0, 1.0));
    vec3 h = vec3(sine * cos(phi), sine * sin(phi), z) + v;
    return normalize(vec3(alpha * h.xy, max(h.z, 1e-6)));
}
float facet_density(float cosine, float alpha) {
    float a2 = alpha * alpha, d = cosine * cosine * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}
float masking(float cosine, float alpha) {
    float a2 = alpha * alpha;
    return 2.0 * cosine / (cosine + sqrt(a2 + (1.0 - a2) * cosine * cosine));
}

const int DIFFUSE_LOBE = 0, GLOSSY_LOBE = 1, FOG_LOBE = 2;
struct Lobe {
    int kind;
    vec3 color;
    float alpha;
};

// Reflected fraction times cosine in rgb, sampling density in a.
vec4 evaluate(Lobe lobe, vec3 view, vec3 light) {
    if (lobe.kind == FOG_LOBE) return vec4(phase(-dot(view, light), lobe.alpha));
    if (light.z <= 0.0 || view.z <= 0.0) return vec4(0.0);
    if (lobe.kind == DIFFUSE_LOBE) return vec4(lobe.color * light.z / PI, light.z / PI);
    vec3 h = normalize(view + light);
    float density = facet_density(h.z, lobe.alpha);
    float g_view = masking(view.z, lobe.alpha), g_light = masking(light.z, lobe.alpha);
    vec3 fresnel = lobe.color + (1.0 - lobe.color) * pow(1.0 - clamp(dot(view, h), 0.0, 1.0), 5.0);
    return vec4(fresnel * density * g_view * g_light / (4.0 * view.z), density * g_view / (4.0 * view.z));
}

int light_kinds() { return int(sun_light.w > 0.5) + int(counters.y > 0) + int(counters.z == 1); }

vec3 direct_light(vec3 point, ivec3 cell, bool has_cell, mat3 frame, vec3 view, Lobe lobe) {
    int kinds = light_kinds();
    if (kinds == 0) return vec3(0.0);
    vec4 u = random();
    int pick = min(int(u.x * float(kinds)), kinds - 1);
    if (sun_light.w < 0.5) pick += 1;
    if (pick == 1 && counters.y == 0) pick = 2;
    vec3 direction, light;
    float pdf, reach = 1e30;
    ivec3 target = ivec3(-1);
    if (pick == 0) {
        float z = mix(1.0, sun.w, u.y), sine = sqrt(max(1.0 - z * z, 0.0)), phi = 2.0 * PI * u.z;
        direction = basis(sun.xyz) * vec3(sine * cos(phi), sine * sin(phi), z);
        pdf = 1.0 / (2.0 * PI * (1.0 - sun.w));
        light = sun_light.rgb * pdf;
    } else if (pick == 1) {
        int index = min(int(u.y * float(counters.y)), counters.y - 1);
        int width = textureSize(emitters, 0).x;
        vec4 emitter = texelFetch(emitters, ivec2(index % width, index / width), 0);
        target = ivec3(emitter.xyz);
        vec3 center = emitter.xyz + 0.5, away = point - center;
        int faces = visible_faces(point, emitter.xyz);
        if (faces == 0) return vec3(0.0);
        int skip = min(int(random().x * float(faces)), faces - 1), axis = 0;
        for (int a = 0; a < 3; ++a)
            if (abs(away[a]) > 0.5 && skip-- == 0) axis = a;
        vec3 normal = vec3(unit(axis)) * sign(away);
        vec3 spot = center + normal * 0.5 + vec3(unit((axis + 1) % 3)) * (u.z - 0.5) + vec3(unit((axis + 2) % 3)) * (u.w - 0.5);
        vec3 path = spot - point;
        reach = length(path);
        direction = path / reach;
        pdf = emitter_pdf(point, target, normal, reach, direction);
        uint color = uint(emitter.w);
        light = linear_color(color) * material(color, 1).z;
    } else {
        ivec2 size = textureSize(sky_image, 0);
        int row = first_reaching(sky_rows, 0, u.y), column = first_reaching(sky_columns, row, u.z);
        vec2 jitter = random().xy;
        vec2 uv = (vec2(column, row) + jitter) / vec2(size);
        float phi = 2.0 * PI * (uv.x - sky_light.w), theta = PI * uv.y;
        direction = vec3(sin(theta) * cos(phi), sin(theta) * sin(phi), cos(theta));
        vec4 texel = texelFetch(sky_image, ivec2(column, row), 0);
        pdf = image_pdf(direction, texel.a);
        light = texel.rgb * sky_light.rgb;
    }
    direction = safe_direction(direction);
    pdf /= float(kinds);
    vec4 reflected = evaluate(lobe, view, direction * frame);
    if (reflected.a <= 0.0 || pdf <= 0.0) return vec3(0.0);
    if (pick != 1 && (counters.w & 1) != 0 && direction.z < 0.0) return vec3(0.0);
    Surface blocker;
    bool blocked = find_surface(point, direction, cell, has_cell, blocker);
    if (pick == 1 ? (!blocked || !blocker.in_grid || blocker.inside != target) : blocked) return vec3(0.0);
    return reflected.rgb * light / pdf * power_weight(pdf, reflected.a) * exp(-fog_depth(point, direction, reach));
}

vec3 around(mat3 frame, vec2 u) {
    float radius = sqrt(u.x), phi = 2.0 * PI * u.y;
    return frame * vec3(radius * cos(phi), radius * sin(phi), sqrt(max(1.0 - u.x, 0.0)));
}

// How much one turn inside wax must keep for the whole to show this color. Kulla and Conty, 2017.
vec3 kept_per_turn(vec3 color) { return 1.0 - exp(color * (-5.09406 + color * (2.61188 - color * 4.31805))); }

vec3 limited(vec3 light, int depth) {
    float peak = max(light.r, max(light.g, light.b));
    return depth == 0 || peak <= BRIGHTEST ? light : light * (BRIGHTEST / peak);
}

// Lines between voxels, and where the surface bends.
vec3 with_lines(Surface s, vec3 color) {
    if (!s.in_grid) return color;
    for (int a = 0; a < 3; ++a) {
        if (abs(s.normal[a]) > 0.5) continue;
        float across = s.point[a];
        if (grid.w > 0.0 && abs(across - lens.z * floor(across / lens.z + 0.5)) < grid.w * lens.z) color = pow(grid.rgb, vec3(2.2));
        if (edge.w <= 0.0) continue;
        float inside = across - float(s.inside[a]);
        ivec3 side = unit(a) * (inside < 0.5 ? -1 : 1);
        if (min(inside, 1.0 - inside) < edge.w && (voxel_at(brick_index, brick_atlas, s.inside + side, bricks.xyz).x == 0u || voxel_at(brick_index, brick_atlas, s.outside + side, bricks.xyz).x != 0u)) return pow(edge.rgb, vec3(2.2));
    }
    return color;
}

vec3 path_light(vec3 origin, vec3 direction, out vec4 albedo, out vec4 guide) {
    vec3 total = vec3(0.0), weight = vec3(1.0);
    uint medium = 0u;
    ivec3 cell = ivec3(0);
    bool has_cell = false, guided = false;
    float pdf = SPECULAR;  // density of the last bounce, or SPECULAR when lights were not sampled directly
    albedo = vec4(1.0);
    guide = vec4(0.0, 0.0, 0.0, 1e4);
    int kinds = light_kinds();
    int depth = 0, scatters = 0, turns = 0;
    while (depth <= bricks.w) {
        bool from_camera = depth + scatters == 0;
        // Light met here may also be sampled from the point before, which counts the same.
        int bounces = depth + scatters - int(pdf > 0.0);
        Surface s;
        bool in_wax = is_kind(medium, WAX);
        float free = in_wax ? -log(1.0 - random().x) / max(material(medium, 1).y, 1e-6) : 1e30;
        bool found = medium != 0u ? march_inside(origin, direction, cell, medium, free, s) : find_surface(origin, direction, cell, has_cell, s);
        if (in_wax && !found) {
            weight *= kept_per_turn(linear_color(medium));
            float survive = turns < 16 ? 1.0 : clamp(max(weight.r, max(weight.g, weight.b)), 0.05, 1.0);
            vec4 u = random();
            if (++turns > WAX_TURNS || u.z > survive) break;
            weight /= survive;
            origin += direction * free;
            float cosine = 1.0 - 2.0 * u.x, sine = sqrt(max(1.0 - cosine * cosine, 0.0)), turn = 2.0 * PI * u.y;
            direction = safe_direction(vec3(sine * cos(turn), sine * sin(turn), cosine));
            continue;
        }
        if (from_camera && found) guide = vec4(s.normal, s.distance);

        if (fog.w > 0.0 && medium == 0u) {
            float reach = found ? s.distance : 1e6, passed = -log(1.0 - random().x);
            if (passed < fog_depth(origin, direction, reach)) {
                if (scatters >= int(fog_shape.z)) break;
                origin += direction * fog_distance(origin, direction, reach, passed);
                has_cell = false;
                guided = true;
                weight *= fog.rgb;
                Lobe lobe = Lobe(FOG_LOBE, vec3(1.0), fog_shape.y);
                total += limited(weight * direct_light(origin, ivec3(0), false, mat3(1.0), -direction, lobe), depth + scatters);
                vec4 u = random();
                float cosine = phase_cosine(fog_shape.y, u.x), sine = sqrt(max(1.0 - cosine * cosine, 0.0)), turn = 2.0 * PI * u.y;
                direction = safe_direction(basis(direction) * vec3(sine * cos(turn), sine * sin(turn), cosine));
                pdf = phase(cosine, fog_shape.y);
                ++scatters;
                float survive = clamp(max(weight.r, max(weight.g, weight.b)), 0.05, 1.0);
                if (scatters > 3 && random().x > survive) break;
                if (scatters > 3) weight /= survive;
                continue;
            }
        }

        if (from_camera && backdrop.w > 1.5 && !(found && s.in_grid)) {
            albedo = vec4(0.0);
            break;
        }
        if (!found) {
            if (from_camera && backdrop.w > 0.5) {
                total = backdrop.rgb;
                break;
            }
            vec3 light = sky_radiance(direction, pdf < 0.0);
            if (counters.z == 1 && pdf > 0.0) light *= power_weight(pdf, image_pdf(direction, image_texel(direction).a) / float(kinds));
            if (sun_light.w > 0.5 && (!from_camera || fog_shape.w > 0.5) && dot(direction, sun.xyz) >= sun.w) {
                float sun_pdf = 1.0 / (2.0 * PI * (1.0 - sun.w));
                light += sun_light.rgb * sun_pdf * (pdf > 0.0 ? power_weight(pdf, sun_pdf / float(kinds)) : 1.0);
            }
            total += limited(weight * light, bounces);
            break;
        }
        if (medium != 0u && !in_wax) weight *= exp(-(1.0 - linear_color(medium)) * material(medium, 1).y * s.distance);

        bool air = s.color == 0u, plane = s.color == GROUND;
        vec4 look = air || plane ? vec4(0.0) : material(s.color, 0);
        uint kind = uint(look.x);
        vec3 color = plane ? pow(ground.rgb, vec3(2.2)) : (air ? vec3(1.0) : with_lines(s, linear_color(s.color)));
        if (!guided && !air && kind != GLASS) {
            guided = true;
            albedo.rgb = kind == METAL || kind == EMISSIVE ? vec3(1.0) : max(color, vec3(0.02));
            guide = vec4(s.normal, guide.w);
        }

        if (kind == EMISSIVE) {
            float share = pdf > 0.0 && s.in_grid ? power_weight(pdf, emitter_pdf(origin, s.inside, s.normal, s.distance, direction) / float(kinds)) : 1.0;
            total += limited(weight * color * material(s.color, 1).z * share, bounces);
            break;
        }

        mat3 frame = basis(s.normal);
        vec3 view = -direction * frame;
        vec4 u = random();
        origin = s.point;
        has_cell = s.in_grid;

        if (in_wax && (air || kind == GLASS || kind == WAX)) {
            // The way out no longer depends on the way in, so it spreads like light off a matte surface.
            medium = s.color;
            cell = s.inside;
            mat3 outward = basis(-s.normal);
            if (medium == 0u) total += limited(weight * direct_light(s.point, cell, true, outward, vec3(0.0, 0.0, 1.0), Lobe(DIFFUSE_LOBE, vec3(1.0), 0.0)), depth + scatters);
            direction = safe_direction(around(outward, u.xy));
            pdf = medium == 0u ? max(dot(direction, -s.normal), 1e-4) / PI : SPECULAR;
            ++depth;
            continue;
        }

        bool interface_hit = air || (kind == GLASS && u.w < material(s.color, 1).x);
        if (interface_hit) {
            float rough = air ? material(medium, 0).y : look.y;
            vec3 facet = rough < SMOOTH ? vec3(0.0, 0.0, 1.0) : visible_normal(view, rough * rough, u.xy);
            float ratio = refraction_of(medium) / refraction_of(s.color);
            float cosine = clamp(dot(view, facet), 0.0, 1.0);
            float sine2 = ratio * ratio * (1.0 - cosine * cosine);
            float reflectance = 1.0;
            float inner = 0.0;
            if (sine2 < 1.0) {
                inner = sqrt(1.0 - sine2);
                float a = (ratio * cosine - inner) / (ratio * cosine + inner), b = (cosine - ratio * inner) / (cosine + ratio * inner);
                reflectance = 0.5 * (a * a + b * b);
            }
            bool reflects = u.z < reflectance;
            vec3 local = reflects ? reflect(-view, facet) : normalize(-view * ratio + facet * (ratio * cosine - inner));
            if (reflects != (local.z > 0.0)) break;
            direction = safe_direction(frame * local);
            cell = reflects ? s.outside : s.inside;
            if (!reflects) medium = s.color;
            pdf = SPECULAR;
        } else {
            Lobe lobe = Lobe(kind == METAL && u.w < look.z ? GLOSSY_LOBE : DIFFUSE_LOBE, color, max(look.y * look.y, 1e-3));
            if (kind == PLASTIC || kind == WAX) {
                // A clear coat reflects a part. The color below gets the rest.
                float straight = (look.w - 1.0) / (look.w + 1.0), least = straight * straight;
                float gloss = least + (1.0 - least) * pow(1.0 - clamp(view.z, 0.0, 1.0), 5.0);
                float below = (1.0 - gloss) * max(color.r, max(color.g, color.b));
                float chance = clamp(gloss / (gloss + below), 0.1, 0.9);
                if (u.w < chance) {
                    weight /= chance;
                    lobe.kind = GLOSSY_LOBE;
                    lobe.color = vec3(least);
                } else {
                    weight *= (1.0 - gloss) / (1.0 - chance);
                    if (kind == WAX) {
                        medium = s.color;
                        cell = s.inside;
                        direction = safe_direction(around(basis(-s.normal), u.xy));
                        pdf = SPECULAR;
                        ++depth;
                        continue;
                    }
                }
            }
            bool mirror = lobe.kind == GLOSSY_LOBE && look.y < SMOOTH;
            if (!mirror && medium == 0u) total += limited(weight * direct_light(s.point, s.outside, s.in_grid, frame, view, lobe), depth + scatters);
            vec3 local;
            if (mirror) {
                local = vec3(-view.xy, view.z);
                weight *= lobe.color + (1.0 - lobe.color) * pow(1.0 - clamp(view.z, 0.0, 1.0), 5.0);
                pdf = SPECULAR;
            } else {
                if (lobe.kind == GLOSSY_LOBE) {
                    local = reflect(-view, visible_normal(view, lobe.alpha, u.xy));
                } else {
                    local = around(mat3(1.0), u.xy);
                }
                vec4 reflected = evaluate(lobe, view, local);
                if (reflected.a <= 0.0) break;
                weight *= reflected.rgb / reflected.a;
                pdf = medium == 0u ? reflected.a : SPECULAR;
            }
            direction = safe_direction(frame * local);
            cell = s.outside;
        }
        if (depth >= 3) {
            float survive = clamp(max(weight.r, max(weight.g, weight.b)), 0.05, 1.0);
            if (random().x > survive) break;
            weight /= survive;
        }
        ++depth;
    }
    return total;
}

// Point on the lens opening: a disk, or a regular polygon of the same radius.
vec2 lens_point(vec2 u) {
    if (lens.x < 2.5) return sqrt(u.x) * vec2(cos(2.0 * PI * u.y), sin(2.0 * PI * u.y));
    float blade = floor(u.y * lens.x), along = fract(u.y * lens.x), wide = 2.0 * PI / lens.x;
    vec2 a = vec2(cos(blade * wide + lens.y), sin(blade * wide + lens.y)), b = vec2(cos((blade + 1.0) * wide + lens.y), sin((blade + 1.0) * wide + lens.y));
    return sqrt(u.x) * mix(a, b, along);
}

// Goes on as if one more sample had shown the same, so that all pixels count alike. What is known of the noise stays as it is.
void keep_light(ivec2 pixel) {
    vec4 color = texelFetch(previous_color, pixel, 0), surface = texelFetch(previous_albedo, pixel, 0);
    float n = float(counters.x), grown = (n + 1.0) / n;
    vec4 known = mean_light(color, surface, n);
    float luminance = luminance_of(known.rgb), square = known.a < 0.0 ? 0.0 : luminance * luminance + known.a * (n + 1.0);
    sum_color = vec4(color.rgb, surface.a * square) * grown;
    sum_albedo = surface * grown;
    sum_normal = texelFetch(previous_normal, pixel, 0) * grown;
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    if ((counters.w & 4) != 0 && texelFetch(noisy, pixel / 8, 0).r < 0.5) {
        keep_light(pixel);
        return;
    }
    pixel_seed = mixed(uint(pixel.x) + mixed(uint(pixel.y)));
    sample_index = uint(counters.x);
    choices = 0u;
    vec4 u = random();
    vec2 screen = ((gl_FragCoord.xy + u.xy - 0.5) / resolution.xy * 2.0 - 1.0) * vec2(1.0, -1.0);
    vec3 offset = right.xyz * screen.x + up.xyz * screen.y;
    bool parallel = eye.w > 0.5 && eye.w < 1.5, panorama = eye.w > 1.5;
    vec3 origin = parallel ? eye.xyz + offset : eye.xyz;
    vec3 direction = parallel ? forward.xyz : forward.xyz + offset;
    if (panorama) {
        float turn = screen.x * PI, tilt = screen.y * PI * 0.5;
        direction = cos(tilt) * (cos(turn) * forward.xyz + sin(turn) * right.xyz) + sin(tilt) * up.xyz;
    } else if (resolution.z > 0.0) {
        vec2 spot = lens_point(u.zw) * resolution.z;
        vec3 shift = normalize(right.xyz) * spot.x + normalize(up.xyz) * spot.y;
        vec3 focus = origin + direction * resolution.w;
        origin += shift;
        direction = focus - origin;
    }
    direction = safe_direction(normalize(direction));
    // A parallel camera starts far away. Fog should not fill that gap.
    float skipped = parallel ? lens.w : 0.0;
    if (direction.z < 0.0) skipped = max(min(skipped, -origin.z / direction.z - 1.0), 0.0);
    origin += direction * skipped;
    vec4 albedo;
    vec4 guide;
    vec3 light = path_light(origin, direction, albedo, guide);
    guide.w += skipped;
    // Infinite, or not a number. Direct3D leaves out isnan().
    if (any(equal(floatBitsToUint(light) & 0x7f800000u, uvec3(0x7f800000u)))) light = vec3(0.0);
    float luminance = luminance_of(light / max(albedo.rgb, vec3(1e-4)));
    sum_color = vec4(light, luminance * luminance);
    sum_albedo = albedo;
    sum_normal = guide;
    if (counters.x > 0) {
        sum_color += texelFetch(previous_color, pixel, 0);
        sum_albedo += texelFetch(previous_albedo, pixel, 0);
        sum_normal += texelFetch(previous_normal, pixel, 0);
    }
}
