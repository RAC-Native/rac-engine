// The view's point lights (rac/scene/light.h's PointData), for the LIT fragment shaders, after light.glsl
struct PointLight {
    vec4 at;      // w: how far it reaches
    vec4 colour;  // w: how much of it is a pool below it
    vec4 aim;     // where it shines to; w: 2 + its cone's cosine, 0: every way
};
const ivec2 kTiles = ivec2(32, 18);
#ifndef RAC_POINTS_SET
#define RAC_POINTS_SET
#endif
layout(std430, RAC_POINTS_SET binding = 7) readonly buffer Points {
    vec4 across, up, ahead;  // a thing's place in the picture, from the eye; ahead.w: how many, the first, light its colour
    uvec4 tiles[kTiles.x * kTiles.y];  // the lights that may reach it, a bit each
    PointLight points[];
};
uvec4 points_near(vec3 from_eye) {
    vec2 seen = vec2(dot(from_eye, across.xyz), dot(from_eye, up.xyz)) / max(dot(from_eye, ahead.xyz), 1e-6);
    ivec2 tile = clamp(ivec2(floor((seen * 0.5 + 0.5) * vec2(kTiles))), ivec2(0), kTiles - 1);
    return tiles[tile.y * kTiles.x + tile.x];
}
float point_aim(PointLight p, vec3 to) {
    if (p.aim.w == 0.0) return 1.0;
    float edge = p.aim.w - 2.0;
    return smoothstep(edge, edge + (1.0 - edge) * 0.4, dot(-to, p.aim.xyz));
}
vec3 points_light(vec3 from_eye, vec3 n) {
    vec3 sum = vec3(0.0);
    uvec4 left = points_near(from_eye);
    int count = int(ahead.w);
    vec3 at = light.eye.xyz + from_eye;
    for (int w = 0; w < 4; ++w) {
        uint bits = left[w];
        while (bits != 0u) {
            int i = 32 * w + findLSB(bits);
            if (i >= count) return sum;
            PointLight p = points[i];
            bits &= bits - 1u;
            vec3 to = p.at.xyz - at;
            float d2 = dot(to, to);
            if (d2 >= p.at.w * p.at.w || d2 <= 0.0) continue;
            float d = sqrt(d2);
            to /= d;
            float facing = dot(n, to);
            if (facing <= 0.0) continue;
            float much = 1.0 - d / p.at.w;
            much = mix(much, much * much * max(to.z, 0.0), p.colour.w);
            sum += p.colour.rgb * (facing * much * point_aim(p, to) * 0.5);
        }
    }
    return sum;
}
