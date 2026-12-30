#version 450

// Halves the image with a smooth kernel, keeping only light above the threshold.
layout(set = 0, binding = 0) uniform sampler2D source;
layout(set = 1, binding = 0, std140) uniform Down { vec4 down; };  // x: threshold, y: horizontal stretch
layout(location = 0) out vec4 result;

vec3 bright(ivec2 p) {
    vec4 c = texelFetch(source, clamp(p, ivec2(0), textureSize(source, 0) - 1), 0);
    float peak = max(c.r, max(c.g, c.b));
    return c.rgb * c.a * max(peak - down.x, 0.0) / max(peak, 1e-6);
}

vec3 bright_between(vec2 p) {
    ivec2 low = ivec2(floor(p));
    float f = p.x - float(low.x);
    return f == 0.0 ? bright(low) : mix(bright(low), bright(low + ivec2(1, 0)), f);
}

void main() {
    vec2 center = floor(gl_FragCoord.xy) * 2.0 + 0.5;
    const float weights[4] = float[4](0.125, 0.375, 0.375, 0.125);
    vec3 total = vec3(0.0);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec2 offset = vec2(float(x) - 1.5, float(y) - 1.5) * vec2(1.0 + down.y, 1.0);
            total += weights[x] * weights[y] * bright_between(center + offset);
        }
    result = vec4(total, 1.0);
}
