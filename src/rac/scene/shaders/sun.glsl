// How much of the sun a pixel sees, 0 .. 1, from the cascades: nine taps of four around it (after light.glsl, in a fragment shader)
layout(binding = 11) uniform sampler2DArrayShadow cascades;
const float kMargin = 0.02, kBand = 0.08;  // of a cascade's side: not read; where it turns into the next

float cascade_tap(int k, vec3 q) {
    float r = 1.0 / float(textureSize(cascades, 0).x), s = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) s += texture(cascades, vec4(q.xy * light.part[k] + vec2(x, y) * r, float(k), q.z));
    return s / 9.0;
}
// (off its own surface, whose normal is n, by the cascade's texels)
vec3 in_cascade(int k, vec3 at, vec3 n) { return (light.to_map[k] * vec4(at + (n * 1.5 + light.sun.xyz) * light.texel[k], 1.0)).xyz; }
float sun_seen(vec3 at, vec3 n) {
    int count = int(light.eye.w);
    for (int k = 0; k < count; ++k) {
        vec3 q = in_cascade(k, at, n);
        float edge = min(min(q.x, q.y), 1.0 - max(q.x, q.y)) - kMargin;  // how far inside
        if (edge <= 0.0 || q.z >= 1.0) continue;
        float seen = cascade_tap(k, q);
        if (k + 1 < count && edge < kBand) seen = mix(cascade_tap(k + 1, in_cascade(k + 1, at, n)), seen, edge / kBand);
        return seen;
    }
    return 1.0;
}
