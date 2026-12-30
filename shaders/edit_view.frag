#version 450
#extension GL_GOOGLE_include_directive : require
#include "traverse.glsl"

layout(set = 0, binding = 0) uniform usampler3D brick_index;
layout(set = 0, binding = 1) uniform usampler3D brick_atlas;
layout(set = 0, binding = 2) uniform sampler2D palette;
layout(set = 0, binding = 3) uniform usampler3D other_index;  // everything around the edited object
layout(set = 0, binding = 4) uniform usampler3D other_atlas;
layout(set = 1, binding = 0, std140) uniform View {
    vec4 eye;           // xyz from the low corner of the working volume, w: 1 for orthographic
    vec4 right;         // scaled so that +-1 reaches the image edge
    vec4 up;
    vec4 forward;
    vec4 resolution;    // xy pixels
    vec4 to_model[3];   // rows, from positions to the edited model's cells
    ivec4 bricks;
    vec4 box;           // size of the working volume, w: 1 to draw its walls
    vec4 background;    // rgb, w: 1 to draw voxel edges
    ivec4 other_bricks;
    vec4 other_shift;   // added to positions, w: how far the surroundings fade
};
layout(location = 0) out vec4 result;

float occupied(usampler3D index, usampler3D atlas, ivec3 grid, ivec3 cell) { return voxel_at(index, atlas, cell, grid).x != 0u ? 1.0 : 0.0; }

float corner_light(float side_a, float side_b, float diagonal) {
    return side_a + side_b > 1.5 ? 0.0 : 1.0 - (side_a + side_b + diagonal) / 3.0;
}

float ambient_occlusion(usampler3D index, usampler3D atlas, ivec3 grid, ivec3 cell, vec3 normal, vec3 point) {
    int axis = abs(normal.x) > 0.5 ? 0 : (abs(normal.y) > 0.5 ? 1 : 2);
    ivec3 u = ivec3(0), v = ivec3(0);
    u[(axis + 1) % 3] = 1;
    v[(axis + 2) % 3] = 1;
    ivec3 base = cell + ivec3(normal);
    float left = occupied(index, atlas, grid, base - u), right_side = occupied(index, atlas, grid, base + u), below = occupied(index, atlas, grid, base - v), above = occupied(index, atlas, grid, base + v);
    vec2 f = clamp(vec2(dot(point - vec3(cell), vec3(u)), dot(point - vec3(cell), vec3(v))), 0.0, 1.0);
    float low = mix(corner_light(left, below, occupied(index, atlas, grid, base - u - v)), corner_light(right_side, below, occupied(index, atlas, grid, base + u - v)), f.x);
    float high = mix(corner_light(left, above, occupied(index, atlas, grid, base - u + v)), corner_light(right_side, above, occupied(index, atlas, grid, base + u + v)), f.x);
    return mix(low, high, f.y);
}

float line_strength(vec2 position, float spacing, float pixel) {
    vec2 d = abs(position - spacing * floor(position / spacing + 0.5));
    return 1.0 - smoothstep(pixel * 0.6, pixel * 1.6, min(d.x, d.y));
}

vec2 in_plane(vec3 point, vec3 normal) { return abs(normal.x) > 0.5 ? point.yz : (abs(normal.y) > 0.5 ? point.xz : point.xy); }

// `normal` is in the scene. Everything else is in the grid.
vec3 shade(usampler3D index, usampler3D atlas, ivec3 grid, Hit hit, vec3 normal, vec3 origin, vec3 direction, float pixel_angle) {
    vec3 point = origin + direction * hit.t;
    vec3 surface = texelFetch(palette, ivec2(int(hit.color), 0), 0).rgb;
    surface = surface * surface;
    float key = max(dot(normal, normalize(vec3(0.45, -0.65, 0.9))), 0.0);
    float sky = 0.55 + 0.25 * normal.z;
    float occlusion = mix(0.42, 1.0, ambient_occlusion(index, atlas, grid, hit.cell, hit.normal, point));
    vec3 color = sqrt(surface * (0.62 * key + sky) * occlusion);
    float pixel = pixel_angle * (eye.w > 0.5 ? 1.0 : hit.t) / max(abs(dot(direction, hit.normal)), 0.15);
    if (background.w > 0.5) color *= 1.0 - 0.22 * line_strength(in_plane(point, hit.normal), 1.0, pixel) * clamp(0.35 / pixel - 0.6, 0.0, 1.0);
    if (hit.marked != 0u) {
        float stripe = step(0.5, fract((gl_FragCoord.x + gl_FragCoord.y) / 14.0));
        color = mix(color, vec3(1.0, 0.72, 0.25), 0.28 + 0.22 * stripe);
    }
    return color;
}

// Distance at which the ray leaves the working volume through a far wall, or -1.
float wall_distance(vec3 origin, vec3 direction) {
    vec3 a = -origin / direction, b = (box.xyz - origin) / direction;
    vec3 near = min(a, b), far = max(a, b);
    float leave = min(far.x, min(far.y, far.z));
    return leave <= max(max(near.x, near.y), max(near.z, 0.0)) ? -1.0 : leave;
}

vec3 wall_color(vec3 origin, vec3 direction, float leave, float pixel_angle, vec3 behind) {
    vec3 normal = vec3(nearest_axis(max(-origin / direction, (box.xyz - origin) / direction)));
    vec3 point = origin + direction * leave;
    float pixel = pixel_angle * (eye.w > 0.5 ? 1.0 : leave) / max(abs(dot(direction, normal)), 0.15);
    vec2 p = in_plane(point, normal);
    float minor = line_strength(p, 1.0, pixel) * clamp(0.35 / pixel - 0.6, 0.0, 1.0);
    float major = line_strength(p, 8.0, pixel);
    vec3 base = normal.z > 0.5 && direction.z < 0.0 ? behind * 1.32 : behind * 1.14;
    return base + 0.055 * minor + 0.11 * major;
}

void main() {
    vec2 screen = (gl_FragCoord.xy / resolution.xy * 2.0 - 1.0) * vec2(1.0, -1.0);
    vec3 offset = right.xyz * screen.x + up.xyz * screen.y;
    bool orthographic = eye.w > 0.5;
    vec3 origin = orthographic ? eye.xyz + offset : eye.xyz;
    vec3 direction = safe_direction(normalize(orthographic ? forward.xyz : forward.xyz + offset));
    float pixel_angle = 2.0 * length(up.xyz) / resolution.y;

    mat3 turn = transpose(mat3(to_model[0].xyz, to_model[1].xyz, to_model[2].xyz));
    vec3 own_origin = turn * origin + vec3(to_model[0].w, to_model[1].w, to_model[2].w), own_direction = turn * direction;
    vec3 other_origin = origin + other_shift.xyz;

    vec3 color = background.rgb;
    Hit hit, other;
    bool own = trace(brick_index, brick_atlas, own_origin, own_direction, bricks.xyz, hit);
    bool around = trace(other_index, other_atlas, other_origin, direction, other_bricks.xyz, other) && (!own || other.t < hit.t);
    if (around) color = mix(shade(other_index, other_atlas, other_bricks.xyz, other, other.normal, other_origin, direction, pixel_angle), background.rgb, other_shift.w);
    else if (own) color = shade(brick_index, brick_atlas, bricks.xyz, hit, hit.normal * turn, own_origin, own_direction, pixel_angle);
    if (box.w > 0.5) {
        float leave = wall_distance(origin, direction);
        // The small margin keeps walls from covering voxels that rest against them.
        bool seen = leave > 0.0 && !(own && !around) && !(around && other.t < leave + 0.01);
        if (seen) color = wall_color(origin, direction, leave, pixel_angle, around ? mix(color, background.rgb, 0.35) : color);
    }
    result = vec4(color, 1.0);
}
