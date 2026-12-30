#version 450

layout(set = 0, binding = 0) uniform sampler2D light;
layout(set = 0, binding = 1) uniform sampler2D albedo;
layout(set = 1, binding = 0, std140) uniform Film {
    vec4 film;      // x: exposure, y: 1 for filmic, z: gamma, w: samples
    vec4 placement; // xy: image origin in the target, zw: target pixels per image pixel
    ivec4 mode;     // x: 1 when light was divided by albedo
};
layout(location = 0) out vec4 result;

void main() {
    ivec2 size = textureSize(light, 0);
    ivec2 p = ivec2(floor((gl_FragCoord.xy - placement.xy) / placement.zw));
    if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size))) {
        result = vec4(0.055, 0.06, 0.07, 1.0);
        return;
    }
    vec3 c = texelFetch(light, p, 0).rgb;
    c = mode.x == 1 ? c * texelFetch(albedo, p, 0).rgb / film.w : c / film.w;
    c *= film.x;
    if (film.y > 0.5) c = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);
    result = vec4(pow(clamp(c, 0.0, 1.0), vec3(1.0 / film.z)), 1.0);
}
