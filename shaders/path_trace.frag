#version 450
#extension GL_GOOGLE_include_directive : require
#include "traverse.glsl"

layout(set = 0, binding = 2) uniform sampler2D palette;
layout(set = 0, binding = 3) uniform sampler2D materials;  // row 0: kind, roughness, metalness, refraction; row 1: transparency, density, radiance
layout(set = 0, binding = 4) uniform sampler2D emitters;   // xyz: cell of a light-emitting voxel
layout(set = 0, binding = 5) uniform sampler2D sky_image;  // rgb: radiance, a: density per texel
layout(set = 0, binding = 6) uniform sampler2D sky_cdf;    // x: within the row, y: over rows (first column)
layout(set = 0, binding = 7) uniform sampler2D previous_color;
layout(set = 0, binding = 8) uniform sampler2D previous_albedo;
layout(set = 0, binding = 9) uniform sampler2D previous_normal;
layout(set = 1, binding = 0, std140) uniform Frame {
    vec4 eye;          // w: 1 for orthographic
    vec4 right;
    vec4 up;
    vec4 forward;
    vec4 resolution;   // xy pixels, z: lens radius, w: focus distance
    ivec4 bricks;      // w: bounces
    ivec4 counters;    // x: sample index, y: emitter count, z: sky kind, w: 1 for ground
    vec4 sun;          // xyz direction, w: cosine of the angular radius
    vec4 sun_light;    // rgb irradiance
    vec4 sky_light;    // rgb, w: image rotation in turns
    vec4 ground;       // rgb
};
layout(location = 0) out vec4 sum_color;   // a: squared luminance
layout(location = 1) out vec4 sum_albedo;
layout(location = 2) out vec4 sum_normal;  // a: distance

const float PI = 3.14159265;
const float SPECULAR = -1.0;
const uint METAL = 1u, GLASS = 2u, EMISSIVE = 3u, GROUND = 256u;

uvec4 random_state;
vec4 random() {
    random_state = random_state * 1664525u + 1013904223u;
    random_state.x += random_state.y * random_state.w;
    random_state.y += random_state.z * random_state.x;
    random_state.z += random_state.x * random_state.y;
    random_state.w += random_state.y * random_state.z;
    random_state ^= random_state >> 16u;
    random_state.x += random_state.y * random_state.w;
    random_state.y += random_state.z * random_state.x;
    random_state.z += random_state.x * random_state.y;
    random_state.w += random_state.y * random_state.z;
    return vec4(random_state >> 8u) / 16777216.0;
}

vec3 linear_color(uint index) { return pow(texelFetch(palette, ivec2(int(index), 0), 0).rgb, vec3(2.2)); }
vec4 material(uint index, int row) { return texelFetch(materials, ivec2(int(index), row), 0); }
bool is_glass(uint index) { return index != 0u && uint(material(index, 0).x) == GLASS; }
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

int search_cdf(int row, int count, float target) {
    int low = 0, high = count - 1;
    while (low < high) {
        int middle = (low + high) / 2;
        float value = row < 0 ? texelFetch(sky_cdf, ivec2(0, middle), 0).y : texelFetch(sky_cdf, ivec2(middle, row), 0).x;
        if (value < target) low = middle + 1;
        else high = middle;
    }
    return low;
}

vec3 sky_radiance(vec3 d) {
    if (counters.z == 1) return image_texel(d).rgb * sky_light.rgb;
    if (counters.z == 0) return sky_light.rgb;
    float height = clamp(d.z, -1.0, 1.0);
    vec3 horizon = vec3(1.0, 0.93, 0.84), zenith = vec3(0.22, 0.42, 0.86), below = vec3(0.36, 0.33, 0.31);
    vec3 base = height > 0.0 ? mix(horizon, zenith, 1.0 - pow(1.0 - height, 3.0)) : mix(horizon, below, clamp(-height * 6.0, 0.0, 1.0));
    float toward_sun = max(dot(d, sun.xyz), 0.0);
    return base * sky_light.rgb + sun_light.rgb * 0.12 * pow(toward_sun, 24.0);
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

bool march_inside(vec3 origin, vec3 direction, ivec3 cell, uint medium, out Surface s) {
    vec3 inverse = 1.0 / direction;
    bvec3 forward_axis = greaterThan(direction, vec3(0.0));
    for (int i = 0; i < MAX_STEPS; ++i) {
        vec3 exits = (vec3(mix(cell, cell + 1, forward_axis)) - origin) * inverse;
        int axis = smallest_axis(exits);
        ivec3 next = cell;
        next[axis] += forward_axis[axis] ? 1 : -1;
        uint color = voxel_at(next, bricks.xyz).x;
        if (color != medium) {
            float t = max(exits[axis], 0.0);
            vec3 normal = vec3(0.0);
            normal[axis] = forward_axis[axis] ? -1.0 : 1.0;
            s = Surface(origin + direction * t, normal, cell, next, color, t, true);
            return true;
        }
        cell = next;
    }
    return false;
}

bool find_surface(vec3 origin, vec3 direction, ivec3 cell, bool has_cell, out Surface s) {
    Hit hit;
    bool found = has_cell ? march(origin, direction, cell, vec3(0.0), 0.0, bricks.xyz, hit) : trace(origin, direction, bricks.xyz, hit);
    if (found) s = Surface(origin + direction * hit.t, hit.normal, hit.cell + ivec3(hit.normal), hit.cell, hit.color, hit.t, true);
    if (counters.w == 1 && direction.z < 0.0 && origin.z > 0.0) {
        float t = -origin.z / direction.z;
        if (!found || t < s.distance) {
            s = Surface(vec3((origin + direction * t).xy, 1e-3), vec3(0.0, 0.0, 1.0), ivec3(0), ivec3(0), GROUND, t, false);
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

struct Lobe {
    bool glossy;
    vec3 color;
    float alpha;
};

// Reflected fraction times cosine in rgb, sampling density in a.
vec4 evaluate(Lobe lobe, vec3 view, vec3 light) {
    if (light.z <= 0.0 || view.z <= 0.0) return vec4(0.0);
    if (!lobe.glossy) return vec4(lobe.color * light.z / PI, light.z / PI);
    vec3 h = normalize(view + light);
    float density = facet_density(h.z, lobe.alpha);
    float g_view = masking(view.z, lobe.alpha), g_light = masking(light.z, lobe.alpha);
    vec3 fresnel = lobe.color + (1.0 - lobe.color) * pow(1.0 - clamp(dot(view, h), 0.0, 1.0), 5.0);
    return vec4(fresnel * density * g_view * g_light / (4.0 * view.z), density * g_view / (4.0 * view.z));
}

int light_kinds() { return int(sun_light.w > 0.5) + int(counters.y > 0) + int(counters.z == 1); }

vec3 direct_light(Surface s, mat3 frame, vec3 view, Lobe lobe) {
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
        vec3 center = emitter.xyz + 0.5, away = s.point - center;
        int faces = visible_faces(s.point, emitter.xyz);
        if (faces == 0) return vec3(0.0);
        int skip = min(int(random().x * float(faces)), faces - 1), axis = 0;
        for (int a = 0; a < 3; ++a)
            if (abs(away[a]) > 0.5 && skip-- == 0) axis = a;
        vec3 normal = vec3(0.0);
        normal[axis] = sign(away[axis]);
        vec3 spot = center + normal * 0.5;
        spot[(axis + 1) % 3] += u.z - 0.5;
        spot[(axis + 2) % 3] += u.w - 0.5;
        vec3 path = spot - s.point;
        reach = length(path);
        direction = path / reach;
        pdf = emitter_pdf(s.point, target, normal, reach, direction);
        uint color = uint(emitter.w);
        light = linear_color(color) * material(color, 1).z;
    } else {
        ivec2 size = textureSize(sky_image, 0);
        int row = search_cdf(-1, size.y, u.y), column = search_cdf(row, size.x, u.z);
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
    if (pick != 1 && counters.w == 1 && direction.z < 0.0) return vec3(0.0);
    Surface blocker;
    bool blocked = find_surface(s.point, direction, s.outside, s.in_grid, blocker);
    if (pick == 1 ? (!blocked || !blocker.in_grid || blocker.inside != target) : blocked) return vec3(0.0);
    return reflected.rgb * light / pdf * power_weight(pdf, reflected.a);
}

vec3 limited(vec3 light, int depth) {
    float peak = max(light.r, max(light.g, light.b));
    return depth == 0 || peak <= 24.0 ? light : light * (24.0 / peak);
}

vec3 path_light(vec3 origin, vec3 direction, out vec3 albedo, out vec4 guide) {
    vec3 total = vec3(0.0), weight = vec3(1.0);
    uint medium = 0u;
    ivec3 cell = ivec3(0);
    bool has_cell = false, guided = false;
    float pdf = SPECULAR;  // density of the last bounce, or SPECULAR when lights were not sampled directly
    albedo = vec3(1.0);
    guide = vec4(0.0, 0.0, 0.0, 1e4);
    int kinds = light_kinds();
    for (int depth = 0; depth <= bricks.w; ++depth) {
        Surface s;
        bool found = medium != 0u ? march_inside(origin, direction, cell, medium, s) : find_surface(origin, direction, cell, has_cell, s);
        if (!found) {
            vec3 light = sky_radiance(direction);
            if (counters.z == 1 && pdf > 0.0) light *= power_weight(pdf, image_pdf(direction, image_texel(direction).a) / float(kinds));
            if (sun_light.w > 0.5 && depth > 0 && dot(direction, sun.xyz) >= sun.w) {
                float sun_pdf = 1.0 / (2.0 * PI * (1.0 - sun.w));
                light += sun_light.rgb * sun_pdf * (pdf > 0.0 ? power_weight(pdf, sun_pdf / float(kinds)) : 1.0);
            }
            total += limited(weight * light, depth);
            break;
        }
        if (medium != 0u) weight *= exp(-(1.0 - linear_color(medium)) * material(medium, 1).y * 4.0 * s.distance);

        bool air = s.color == 0u, plane = s.color == GROUND;
        vec4 look = air || plane ? vec4(0.0) : material(s.color, 0);
        uint kind = uint(look.x);
        vec3 color = plane ? pow(ground.rgb, vec3(2.2)) : (air ? vec3(1.0) : linear_color(s.color));
        if (!guided && !air && kind != GLASS) {
            guided = true;
            albedo = kind == METAL || kind == EMISSIVE ? vec3(1.0) : max(color, vec3(0.02));
            guide = vec4(s.normal, depth == 0 ? s.distance : guide.w);
        }
        if (depth == 0) guide = vec4(s.normal, s.distance);

        if (kind == EMISSIVE) {
            float share = pdf > 0.0 && s.in_grid ? power_weight(pdf, emitter_pdf(origin, s.inside, s.normal, s.distance, direction) / float(kinds)) : 1.0;
            total += limited(weight * color * material(s.color, 1).z * share, depth);
            break;
        }

        mat3 frame = basis(s.normal);
        vec3 view = -direction * frame;
        vec4 u = random();
        origin = s.point;
        has_cell = s.in_grid;

        bool interface_hit = air || (kind == GLASS && u.w < material(s.color, 1).x);
        if (interface_hit) {
            float rough = air ? material(medium, 0).y : look.y;
            vec3 facet = rough < 0.03 ? vec3(0.0, 0.0, 1.0) : visible_normal(view, rough * rough, u.xy);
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
            Lobe lobe = Lobe(kind == METAL && u.w < look.z, color, max(look.y * look.y, 1e-3));
            bool mirror = lobe.glossy && look.y < 0.03;
            if (!mirror && medium == 0u) total += limited(weight * direct_light(s, frame, view, lobe), depth);
            vec3 local;
            if (mirror) {
                local = vec3(-view.xy, view.z);
                weight *= color + (1.0 - color) * pow(1.0 - clamp(view.z, 0.0, 1.0), 5.0);
                pdf = SPECULAR;
            } else {
                if (lobe.glossy) {
                    local = reflect(-view, visible_normal(view, lobe.alpha, u.xy));
                } else {
                    float radius = sqrt(u.x), phi = 2.0 * PI * u.y;
                    local = vec3(radius * cos(phi), radius * sin(phi), sqrt(max(1.0 - u.x, 0.0)));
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
    }
    return total;
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    random_state = uvec4(uint(pixel.x), uint(pixel.y), uint(counters.x), 0x9e3779b9u);
    random();
    vec4 u = random();
    vec2 screen = ((gl_FragCoord.xy + u.xy - 0.5) / resolution.xy * 2.0 - 1.0) * vec2(1.0, -1.0);
    vec3 offset = right.xyz * screen.x + up.xyz * screen.y;
    vec3 origin = eye.w > 0.5 ? eye.xyz + offset : eye.xyz;
    vec3 direction = eye.w > 0.5 ? forward.xyz : forward.xyz + offset;
    if (resolution.z > 0.0) {
        float radius = resolution.z * sqrt(u.z), phi = 2.0 * PI * u.w;
        vec3 shift = normalize(right.xyz) * radius * cos(phi) + normalize(up.xyz) * radius * sin(phi);
        vec3 focus = origin + direction * resolution.w;
        origin += shift;
        direction = focus - origin;
    }
    vec3 albedo;
    vec4 guide;
    vec3 light = path_light(origin, safe_direction(normalize(direction)), albedo, guide);
    if (any(isnan(light)) || any(isinf(light))) light = vec3(0.0);
    float luminance = dot(light / albedo, vec3(0.2126, 0.7152, 0.0722));
    sum_color = vec4(light, luminance * luminance);
    sum_albedo = vec4(albedo, 1.0);
    sum_normal = guide;
    if (counters.x > 0) {
        sum_color += texelFetch(previous_color, pixel, 0);
        sum_albedo += texelFetch(previous_albedo, pixel, 0);
        sum_normal += texelFetch(previous_normal, pixel, 0);
    }
}
