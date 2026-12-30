#version 450

// Mean light after exposure, before tone mapping. Edges of transparent images keep their own color, with coverage in alpha.
layout(set = 0, binding = 0) uniform sampler2D light;
layout(set = 0, binding = 1) uniform sampler2D albedo;
layout(set = 1, binding = 0, std140) uniform Resolve { vec4 resolve; };  // x: exposure, y: samples, z: 1 when light was divided by albedo
layout(location = 0) out vec4 result;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 surface = texelFetch(albedo, p, 0) / resolve.y;
    vec3 c = texelFetch(light, p, 0).rgb;
    c = resolve.z > 0.5 ? c * surface.rgb : c / resolve.y;
    result = surface.a < 1e-3 ? vec4(0.0) : vec4(c * resolve.x / surface.a, surface.a);
}
