float luminance_of(vec3 light) { return dot(light, vec3(0.2126, 0.7152, 0.0722)); }

// Of the sums of n samples: the mean light divided by surface color, and the variance of that mean. Negative where the image is empty.
vec4 mean_light(vec4 light, vec4 surface, float n) {
    if (surface.a < 1e-3 * n) return vec4(0.0, 0.0, 0.0, -1.0);
    vec3 mean = light.rgb / max(surface.rgb, vec3(1e-4));
    float luminance = luminance_of(mean);
    return vec4(mean, max(light.a / surface.a - luminance * luminance, 0.0) / n);
}
