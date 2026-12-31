#version 450

// One step of an edge-stopping filter with growing holes. Works on light divided by surface color.
layout(set = 0, binding = 0) uniform sampler2D light;   // rgb mean, a: variance of the mean, negative where the image is empty. Sums on the first pass.
layout(set = 0, binding = 1) uniform sampler2D albedo;  // sums
layout(set = 0, binding = 2) uniform sampler2D guide;   // sums: normal, distance
layout(set = 1, binding = 0, std140) uniform Step { ivec4 step_info; };  // x: spacing, y: samples, z: 1 on the first pass
layout(location = 0) out vec4 result;

float luminance_of(vec3 light) { return dot(light, vec3(0.2126, 0.7152, 0.0722)); }

vec4 light_at(ivec2 p) {
    vec4 v = texelFetch(light, p, 0);
    if (step_info.z == 0) return v;
    float n = float(step_info.y);
    vec4 surface = texelFetch(albedo, p, 0);
    if (surface.a < 1e-3 * n) return vec4(0.0, 0.0, 0.0, -1.0);
    vec3 mean = v.rgb / max(surface.rgb, vec3(1e-4));
    float luminance = luminance_of(mean);
    return vec4(mean, max(v.a / surface.a - luminance * luminance, 0.0) / n);
}

void main() {
    ivec2 center = ivec2(gl_FragCoord.xy), size = textureSize(light, 0);
    vec4 middle = light_at(center);
    if (middle.a < 0.0) {
        result = middle;
        return;
    }
    vec4 middle_guide = texelFetch(guide, center, 0) / float(step_info.y);
    float middle_luminance = luminance_of(middle.rgb);

    // One sample tells nothing about its noise. The pixels around it do.
    bool alone = step_info.z == 1 && step_info.y == 1;
    float local_variance = 0.0, local_weight = 0.0, sum = 0.0, squares = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            float w = float((2 - abs(x)) * (2 - abs(y)));
            vec4 other = light_at(clamp(center + ivec2(x, y), ivec2(0), size - 1));
            if (other.a < 0.0) continue;
            float luminance = luminance_of(other.rgb);
            sum += w * luminance;
            squares += w * luminance * luminance;
            local_variance += w * other.a;
            local_weight += w;
        }
    float mean = sum / local_weight, variance = alone ? max(squares / local_weight - mean * mean, 0.0) : local_variance / local_weight;
    float tolerance = 3.0 * sqrt(variance) + 1e-4;

    float depth_tolerance = 0.02 * middle_guide.w + 0.25 * float(step_info.x);

    const float kernel[3] = float[3](0.375, 0.25, 0.0625);
    vec4 total = vec4(0.0);
    float weights = 0.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            ivec2 p = center + ivec2(x, y) * step_info.x;
            if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size))) continue;
            vec4 other = light_at(p);
            if (other.a < 0.0) continue;
            vec4 other_guide = texelFetch(guide, p, 0) / float(step_info.y);
            float facing = clamp(dot(middle_guide.xyz, other_guide.xyz) + step(dot(middle_guide.xyz, middle_guide.xyz) + dot(other_guide.xyz, other_guide.xyz), 0.02), 0.0, 1.0);
            facing *= facing;
            facing *= facing;
            facing *= facing;
            facing *= facing;
            float depth = abs(middle_guide.w - other_guide.w) / depth_tolerance, bright = abs(middle_luminance - luminance_of(other.rgb)) / tolerance;
            float w = kernel[abs(x)] * kernel[abs(y)] * facing * facing * facing * exp(-depth - bright);
            total += vec4(other.rgb * w, (alone ? variance : other.a) * w * w);
            weights += w;
        }
    result = weights < 1e-6 ? middle : vec4(total.rgb / weights, total.a / (weights * weights));
}
