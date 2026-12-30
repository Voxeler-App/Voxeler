#version 450

// Adds the next smaller level, enlarged smoothly.
layout(set = 0, binding = 0) uniform sampler2D level;
layout(set = 0, binding = 1) uniform sampler2D smaller;
layout(set = 1, binding = 0, std140) uniform Up { vec4 up; };  // x: weight of this level, y: weight of the smaller one
layout(location = 0) out vec4 result;

vec3 enlarged(vec2 position) {
    vec2 at = position * 0.5 - 0.5;
    ivec2 low = ivec2(floor(at)), last = textureSize(smaller, 0) - 1;
    vec2 f = at - vec2(low);
    vec3 a = texelFetch(smaller, clamp(low, ivec2(0), last), 0).rgb, b = texelFetch(smaller, clamp(low + ivec2(1, 0), ivec2(0), last), 0).rgb;
    vec3 c = texelFetch(smaller, clamp(low + ivec2(0, 1), ivec2(0), last), 0).rgb, d = texelFetch(smaller, clamp(low + 1, ivec2(0), last), 0).rgb;
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void main() { result = vec4(up.x * texelFetch(level, ivec2(gl_FragCoord.xy), 0).rgb + up.y * enlarged(gl_FragCoord.xy), 1.0); }
