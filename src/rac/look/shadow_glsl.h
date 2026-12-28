// rac/look/shadow_glsl.h: the sun's shadows as GLSL bodies (docs/graphics.md, G4), after rac/look/glsl.h's way: a game's head comes first,
// with its #version, its inputs and what each body names. LookGlsl.cmake writes them as files too.
//
//   kSunSeenBody   how much of the sun a point sees, from the three maps of rac/look/cascades.h. Names: uShMap (sampler2DArrayShadow, linear,
//                  what is nearer the sun is less), uShCasc[3] (mat4, Cascade::to_map), uShPart, uShTexel (vec3, Cascade's), uShSun (vec3,
//                  toward it). Gives sh_sun_seen(point, face's normal, cascade) (RAC1's sh_prepare, its loop)
//   kSunShadeBody  the shadows on a finished picture, whose lights are in its colours already: what to multiply it by, from its depth alone.
//                  After kSunSeenBody. Names besides: vUv, FragColor, uShKey (vec3: the key light as the light sets hold it),
//                  uShKeyAway (their factor for the faces turned away), uShStrength (0 .. 1), uShSunK (the sun's weight), uShEye (vec3);
//                  RAC_LOOK_SKY(d), RAC_LOOK_KEY(d), RAC_LOOK_DTEX(uv), RAC_LOOK_DSIZE as kMxaoCommon's; RAC_LOOK_WORLD(uv, d), the
//                  point of the world there; RAC_LOOK_CLEAR(P), what the fog leaves of its colour
//   kSunCubeBody   a lamp's shadow from its cube of maps (RAC1's sh_points). Names: uPtMap (samplerCubeArrayShadow), uPtNear
#ifndef RAC_LOOK_SHADOW_GLSL_H
#define RAC_LOOK_SHADOW_GLSL_H

namespace rac::look::glsl {

inline constexpr const char* kSunSeenBody = R"glsl(
const float kShMargin = 0.02, kShBand = 0.08;  // (rac/look/cascades.h kCascadeMargin, kCascadeBand)
float sh_tap(int k, vec3 p) {
    vec4 q = uShCasc[k] * vec4(p, 1.0);
    float r = 1.0 / (float(textureSize(uShMap, 0).x) * uShPart[k]);
    float s = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            s += texture(uShMap, vec4((q.xy + vec2(x, y) * r) * uShPart[k], float(k), q.z));
    return s / 9.0;
}
bool sh_inside(int k, vec3 p, float m) {
    vec4 q = uShCasc[k] * vec4(p, 1.0);
    return all(greaterThan(q.xy, vec2(m))) && all(lessThan(q.xy, vec2(1.0 - m))) && q.z < 1.0;
}
// (off its own surface by the cascade's texels)
vec3 sh_off(int k, vec3 at, vec3 n) { return at + n * (uShTexel[k] * 1.5) + uShSun * (uShTexel[k] * 1.0); }
float sh_sun_seen(vec3 at, vec3 n, out int casc) {
    casc = -1;
    for (int k = 0; k < 3; ++k) {
        vec3 p = sh_off(k, at, n);
        if (!sh_inside(k, p, kShMargin)) continue;
        float vis = sh_tap(k, p);
        casc = k;
        if (k + 1 < 3 && !sh_inside(k, p, kShMargin + kShBand)) {  // (the band: into the next)
            vec4 q = uShCasc[k] * vec4(p, 1.0);
            vec2 e = min(q.xy - kShMargin, 1.0 - kShMargin - q.xy);
            float t = clamp(min(e.x, e.y) / kShBand, 0.0, 1.0);
            vis = mix(sh_tap(k + 1, sh_off(k + 1, at, n)), vis, t);
        }
        return vis;
    }
    return 1.0;
}
)glsl";

inline constexpr const char* kSunShadeBody = R"glsl(
// What the world's colours hold besides the key light: 48, 39, 37, 40, 63 and 34 of 255 on average on six of RAC1's levels
const float kShBase = 0.17;
// the face's normal: across each axis the neighbour whose depth is nearer this one's
vec3 sh_face(vec2 uv, float d, vec3 at) {
    vec2 tx = 1.0 / RAC_LOOK_DSIZE;
    vec2 ox = vec2(tx.x, 0.0), oy = vec2(0.0, tx.y);
    float l = RAC_LOOK_DTEX(uv - ox), r = RAC_LOOK_DTEX(uv + ox), u = RAC_LOOK_DTEX(uv - oy), b = RAC_LOOK_DTEX(uv + oy);
    float k = RAC_LOOK_KEY(d);
    vec3 dx = abs(RAC_LOOK_KEY(r) - k) < abs(k - RAC_LOOK_KEY(l)) ? RAC_LOOK_WORLD(uv + ox, r) - at : at - RAC_LOOK_WORLD(uv - ox, l);
    vec3 dy = abs(RAC_LOOK_KEY(b) - k) < abs(k - RAC_LOOK_KEY(u)) ? RAC_LOOK_WORLD(uv + oy, b) - at : at - RAC_LOOK_WORLD(uv - oy, u);
    vec3 n = cross(dx, dy);
    float nl = length(n);
    n = nl > 0.0 ? n / nl : uShSun;
    return dot(n, uShEye - at) < 0.0 ? -n : n;
}
void main() {
    FragColor = vec4(1.0);
    float d = RAC_LOOK_DTEX(vUv);
    if (RAC_LOOK_SKY(d)) return;
    vec3 at = RAC_LOOK_WORLD(vUv, d);
    vec3 n = sh_face(vUv, d, at);
    float ndl = dot(n, uShSun), facing = smoothstep(0.0, 0.25, ndl);
    if (facing <= 0.0) return;  // (turned away: its colour lacks the sun already)
    int casc;
    float hidden = 1.0 - sh_sun_seen(at, n, casc);
    if (hidden <= 0.0) return;
    // the key light's part of the colour there, by the game's own sum (128 of 255 is a surface's own colour)
    vec3 key = uShKey * (128.0 / 255.0) * max(ndl, uShKeyAway * ndl);
    vec3 part = key / (key + kShBase);
    FragColor = vec4(1.0 - part * (hidden * uShStrength * uShSunK * facing * RAC_LOOK_CLEAR(at)), 1.0);
}
)glsl";

inline constexpr const char* kSunCubeBody = R"glsl(
// (`at` off its surface already; `far`: the lamp's reach)
float sh_cube(vec3 at, vec3 lamp, float far, float layer) {
    vec3 v = at - lamp;
    float f = far, nn = uPtNear;
    vec3 a = abs(v);
    float z = max(max(a.x, a.y), a.z);
    float ref = 0.5 * ((f + nn) / (f - nn) - (2.0 * f * nn) / ((f - nn) * z)) + 0.5 - 0.0002;
    float o = 0.015 * z;
    return 0.25 * (texture(uPtMap, vec4(v + vec3(o, o, 0.0), layer), ref) + texture(uPtMap, vec4(v + vec3(-o, 0.0, o), layer), ref) +
                   texture(uPtMap, vec4(v + vec3(0.0, -o, -o), layer), ref) + texture(uPtMap, vec4(v + vec3(o, -o, o), layer), ref));
}
)glsl";

}  // namespace rac::look::glsl

#endif
