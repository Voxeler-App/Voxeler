#version 450
#extension GL_GOOGLE_include_directive : require
#include "traverse.glsl"

layout(set = 0, binding = 2) uniform sampler2D palette;
layout(set = 1, binding = 0, std140) uniform View {
    vec4 eye;         // xyz grid space, w: 1 for orthographic
    vec4 right;       // scaled so that +-1 reaches the image edge
    vec4 up;
    vec4 forward;
    vec4 resolution;  // xy pixels
    ivec4 bricks;
    vec4 box_low;     // working volume, w: 1 to draw its walls
    vec4 box_high;    // w: 1 to draw voxel edges
    vec4 background;
};
layout(location = 0) out vec4 result;

float occupied(ivec3 cell) { return voxel_at(cell, bricks.xyz).x != 0u ? 1.0 : 0.0; }

float corner_light(float side_a, float side_b, float diagonal) {
    return side_a + side_b > 1.5 ? 0.0 : 1.0 - (side_a + side_b + diagonal) / 3.0;
}

float ambient_occlusion(ivec3 cell, vec3 normal, vec3 point) {
    int axis = abs(normal.x) > 0.5 ? 0 : (abs(normal.y) > 0.5 ? 1 : 2);
    ivec3 u = ivec3(0), v = ivec3(0);
    u[(axis + 1) % 3] = 1;
    v[(axis + 2) % 3] = 1;
    ivec3 base = cell + ivec3(normal);
    float left = occupied(base - u), right_side = occupied(base + u), below = occupied(base - v), above = occupied(base + v);
    vec2 f = clamp(vec2(dot(point - vec3(cell), vec3(u)), dot(point - vec3(cell), vec3(v))), 0.0, 1.0);
    float low = mix(corner_light(left, below, occupied(base - u - v)), corner_light(right_side, below, occupied(base + u - v)), f.x);
    float high = mix(corner_light(left, above, occupied(base - u + v)), corner_light(right_side, above, occupied(base + u + v)), f.x);
    return mix(low, high, f.y);
}

float line_strength(vec2 position, float spacing, float pixel) {
    vec2 d = abs(position - spacing * floor(position / spacing + 0.5));
    return 1.0 - smoothstep(pixel * 0.6, pixel * 1.6, min(d.x, d.y));
}

vec2 in_plane(vec3 point, vec3 normal) { return abs(normal.x) > 0.5 ? point.yz : (abs(normal.y) > 0.5 ? point.xz : point.xy); }

vec3 wall_color(vec3 origin, vec3 direction, float pixel_angle, vec3 behind) {
    vec3 a = (box_low.xyz - origin) / direction, b = (box_high.xyz - origin) / direction;
    vec3 near = min(a, b), far = max(a, b);
    float leave = min(far.x, min(far.y, far.z));
    if (leave <= max(max(near.x, near.y), max(near.z, 0.0))) return behind;
    int axis = smallest_axis(far);
    vec3 normal = vec3(0.0);
    normal[axis] = 1.0;
    vec3 point = origin + direction * leave;
    float pixel = pixel_angle * (eye.w > 0.5 ? 1.0 : leave) / max(abs(direction[axis]), 0.15);
    vec2 p = in_plane(point - box_low.xyz, normal);
    float minor = line_strength(p, 1.0, pixel) * clamp(0.35 / pixel - 0.6, 0.0, 1.0);
    float major = line_strength(p, 8.0, pixel);
    vec3 base = axis == 2 && direction.z < 0.0 ? background.rgb * 1.32 : background.rgb * 1.14;
    return base + 0.055 * minor + 0.11 * major;
}

void main() {
    vec2 screen = (gl_FragCoord.xy / resolution.xy * 2.0 - 1.0) * vec2(1.0, -1.0);
    vec3 offset = right.xyz * screen.x + up.xyz * screen.y;
    bool orthographic = eye.w > 0.5;
    vec3 origin = orthographic ? eye.xyz + offset : eye.xyz;
    vec3 direction = safe_direction(normalize(orthographic ? forward.xyz : forward.xyz + offset));
    float pixel_angle = 2.0 * length(up.xyz) / resolution.y;

    vec3 color = background.rgb;
    Hit hit;
    if (trace(origin, direction, bricks.xyz, hit)) {
        vec3 point = origin + direction * hit.t;
        vec3 surface = texelFetch(palette, ivec2(int(hit.color), 0), 0).rgb;
        surface = surface * surface;
        float key = max(dot(hit.normal, normalize(vec3(0.45, -0.65, 0.9))), 0.0);
        float sky = 0.55 + 0.25 * hit.normal.z;
        float occlusion = mix(0.42, 1.0, ambient_occlusion(hit.cell, hit.normal, point));
        color = sqrt(surface * (0.62 * key + sky) * occlusion);
        float pixel = pixel_angle * (orthographic ? 1.0 : hit.t) / max(abs(dot(direction, hit.normal)), 0.15);
        vec2 p = in_plane(point, hit.normal);
        if (box_high.w > 0.5) color *= 1.0 - 0.22 * line_strength(p, 1.0, pixel) * clamp(0.35 / pixel - 0.6, 0.0, 1.0);
        if (hit.marked != 0u) {
            float stripe = step(0.5, fract((gl_FragCoord.x + gl_FragCoord.y) / 14.0));
            color = mix(color, vec3(1.0, 0.72, 0.25), 0.28 + 0.22 * stripe);
        }
    } else if (box_low.w > 0.5) {
        color = wall_color(origin, direction, pixel_angle, color);
    }
    result = vec4(color, 1.0);
}
