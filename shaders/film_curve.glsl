// From light to the colors of a picture.
vec3 on_film(vec3 light, bool filmic, float gamma) {
    vec3 c = filmic ? light * (2.51 * light + 0.03) / (light * (2.43 * light + 0.59) + 0.14) : light;
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / gamma));
}
