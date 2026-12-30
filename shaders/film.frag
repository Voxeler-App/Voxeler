#version 450

layout(set = 0, binding = 0) uniform sampler2D light;
layout(set = 0, binding = 1) uniform sampler2D bloom;  // half the size of light, alpha 1
layout(set = 1, binding = 0, std140) uniform Film {
    vec4 film;      // x: bloom strength, y: 1 for filmic, z: gamma, w: vignette
    vec4 placement; // xy: image origin in the target, zw: target pixels per image pixel
    vec4 shown;     // x: 1 to show a checkerboard behind transparent parts
};
layout(location = 0) out vec4 result;

// Color is multiplied by coverage, so blending does not darken edges.
vec4 texel(sampler2D image, ivec2 p) {
    vec4 c = texelFetch(image, clamp(p, ivec2(0), textureSize(image, 0) - 1), 0);
    return vec4(c.rgb * c.a, c.a);
}

vec4 blended(sampler2D image, vec2 position) {
    vec2 at = position - 0.5, f = fract(at);
    ivec2 low = ivec2(floor(at));
    return mix(mix(texel(image, low), texel(image, low + ivec2(1, 0)), f.x), mix(texel(image, low + ivec2(0, 1)), texel(image, low + 1), f.x), f.y);
}

void main() {
    ivec2 size = textureSize(light, 0);
    vec2 position = (gl_FragCoord.xy - placement.xy) / placement.zw;
    if (any(lessThan(position, vec2(0.0))) || any(greaterThanEqual(position, vec2(size)))) {
        result = vec4(0.055, 0.06, 0.07, 1.0);
        return;
    }
    vec4 source = blended(light, position);
    float alpha = source.a;
    vec3 c = source.rgb;
    if (film.x > 0.0) {
        vec3 extra = film.x * blended(bloom, position * 0.5).rgb;
        alpha = clamp(alpha + max(extra.r, max(extra.g, extra.b)), alpha, 1.0);
        c += extra;
    }
    c /= max(alpha, 1e-4);
    vec2 from_center = position / vec2(size) * 2.0 - 1.0;
    c *= 1.0 / pow(1.0 + film.w * dot(from_center, from_center), 2.0);
    if (film.y > 0.5) c = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);
    c = pow(clamp(c, 0.0, 1.0), vec3(1.0 / film.z));
    if (shown.x > 0.5) {
        ivec2 square = ivec2(gl_FragCoord.xy) / 16;
        result = vec4(mix(vec3((square.x + square.y) % 2 == 0 ? 0.22 : 0.28), c, alpha), 1.0);
        return;
    }
    result = vec4(c, alpha);
}
