#version 450
#extension GL_GOOGLE_include_directive : require
#include "film_curve.glsl"
#include "mean_light.glsl"

// Where a picture needs more samples: 1 for 8 x 8 pixels with noise that shows, or 0.
layout(set = 0, binding = 0) uniform sampler2D light;   // sums, or what the denoiser made of them
layout(set = 0, binding = 1) uniform sampler2D albedo;  // sums
layout(set = 1, binding = 0, std140) uniform Noise {
    vec4 noise;  // x: samples, y: 1 when denoised, z: noise to accept, as a part of the way from black to white
    vec4 film;   // x: exposure, y: 1 for filmic, z: gamma
};
layout(location = 0) out vec4 result;

void main() {
    ivec2 size = textureSize(light, 0);
    // Half of the parts around it as well, so that no border shows between them.
    ivec2 first = ivec2(gl_FragCoord.xy) * 8 - 4;
    float sum = 0.0, count = 0.0;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            ivec2 p = first + ivec2(x, y);
            if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size))) continue;
            vec4 surface = texelFetch(albedo, p, 0), found = texelFetch(light, p, 0);
            if (noise.y < 0.5) found = mean_light(found, surface, noise.x);
            count += 1.0;
            if (found.a < 0.0) continue;
            vec3 color = surface.rgb / noise.x * film.x;
            float shown = luminance_of(found.rgb * color), more = shown + sqrt(found.a) * luminance_of(color);
            vec2 seen = on_film(vec3(shown, more, 0.0), film.y > 0.5, film.z).xy;
            sum += (seen.y - seen.x) * (seen.y - seen.x);
        }
    result = vec4(sqrt(sum / count) > noise.z ? 1.0 : 0.0);
}
