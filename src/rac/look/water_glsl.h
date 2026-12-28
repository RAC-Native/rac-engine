// rac/look/water_glsl.h: the shared GLSL of water that reacts (module look; the waves themselves: module water, docs/water.md): the
// slope of the waves around the view, what lies under the water seen through them, bent, and the water less clear at a flat angle.
//
// kMatWaves goes after kMatRelief and before kMatSurface (material_glsl.h), whose water calls it. Only with RAC_LOOK_WAVES defined:
// without it the text is empty and the water as it was. What the head gives besides material_glsl.h's:
//   sampler2D uWvMap   the heights and the foam (rac::water::Waves::texels), R32G32F, no filter, clamped
//   vec4 uWvBox        Waves::box: the grid's corner, cells a unit, the waves' strength; w 0 (the option off, or no wave): no slope
//   vec4 uWvLook       x how much of what lies under is bent (0 none, 1 as in water), y how many units of water it is bent over at
//                      most, z how much the water hides at a flat angle (0 as the game drew it, 1 all of it at the horizon), w how much
//                      the waves show by themselves (0 not at all, 1 the measure): the light on their crests, the foam where they are
//                      steep, their slope stronger near the grid's middle. Dark water has nothing to mirror nor to bend: only
//                      this shows them there
// Then, where the game puts the water over the picture, premultiplied (pm its colour times as, as its share), last of all:
//   wv_over(pm, as);
// Water that is only added to the picture, or that covers it: as 1, for the light alone. Water drawn in layers: wv_layer() before it
#ifndef RAC_LOOK_WATER_GLSL_H
#define RAC_LOOK_WATER_GLSL_H

namespace rac::look::glsl {

inline constexpr const char* kMatWaves = R"glsl(
#ifdef RAC_LOOK_WAVES
/* water that reacts (docs/water.md in the engine): set by sm_material's water, read by wv_over */
vec4 wv_under = vec4(0.0);  /* what lies under, seen through the waves, and its share (0: as the game draws it) */
float wv_flat = 0.0;        /* how much more the water hides, by the angle it is seen at */
float wv_high = 0.0;        /* how high the wave stands here, faded as its slope (wv_slope) */
float wv_froth = 0.0;       /* and the foam lying here, 0..1 */
vec3 wv_light = vec3(0.0);  /* the light on the waves, over everything under it */
float wv_foam = 0.0;        /* and how much of what lies under their foam covers */
/* the heights' gradient (a unit of the grid) and the height at q, in cells. A cubic B-spline over 4 x 4 heights: a slope with no
   corner at the cells' edges, whose lights would show them */
vec3 wv_tap(vec2 q, float side) {
    vec2 i = floor(q), f = q - i, g = 1.0 - f;
    vec4 a = textureGather(uWvMap, i / side), b = textureGather(uWvMap, (i + vec2(2.0, 0.0)) / side);
    vec4 c = textureGather(uWvMap, (i + vec2(0.0, 2.0)) / side), d = textureGather(uWvMap, (i + 2.0) / side);
    /* (a gather's four: w z the first row, x y the second) */
    mat4 m = mat4(vec4(a.w, a.z, b.w, b.z), vec4(a.x, a.y, b.x, b.y), vec4(c.w, c.z, d.w, d.z), vec4(c.x, c.y, d.x, d.y));
    vec4 sx = vec4(g.x * g.x * g.x, 4.0 + f.x * f.x * (3.0 * f.x - 6.0), 4.0 + g.x * g.x * (3.0 * g.x - 6.0), f.x * f.x * f.x) / 6.0;
    vec4 sy = vec4(g.y * g.y * g.y, 4.0 + f.y * f.y * (3.0 * f.y - 6.0), 4.0 + g.y * g.y * (3.0 * g.y - 6.0), f.y * f.y * f.y) / 6.0;
    vec4 tx = vec4(-g.x * g.x, f.x * (3.0 * f.x - 4.0), g.x * (4.0 - 3.0 * g.x), f.x * f.x) * 0.5;
    vec4 ty = vec4(-g.y * g.y, f.y * (3.0 * f.y - 4.0), g.y * (4.0 - 3.0 * g.y), f.y * f.y) * 0.5;
    return vec3(dot(tx, m * sy), dot(sx, m * ty), dot(sx, m * sy));
}
/* the waves' slope (the height's gradient in world x, y) at a point seen from V; px the pixel's size on the water in world units, the
   longer way: seen flat it is a strip drawn out along the view. So the slope is the mean of three along the strip where it is long */
vec2 wv_slope(vec2 p, vec3 V, float px) {
    if (uWvBox.w <= 0.0) return vec2(0.0);
    float side = float(textureSize(uWvMap, 0).x);
    vec2 q = (p - uWvBox.xy) * uWvBox.z;
    vec2 e = min(q, side - 1.0 - q) / side;
    /* (faded at the grid's edge, and where a ring is finer than some four pixels - thirds of a strip -: farther off it would only glitter) */
    float fine = px * max(abs(V.z), 1.0 / 3.0);
    float w = uWvBox.w * smoothstep(0.02, 0.14, min(e.x, e.y)) * (1.0 - smoothstep(0.08, 0.3, fine));
    if (w <= 0.0) return vec2(0.0);
    vec3 g = wv_tap(q, side);
    if (px > 0.05) {
        vec2 d = V.xy * (px * uWvBox.z / (3.0 * max(length(V.xy), 1e-3)));
        g = (g + wv_tap(q - d, side) + wv_tap(q + d, side)) / 3.0;
    }
    wv_high = g.z * w;
    vec2 i = floor(q), f = q - i;
    vec4 fo = textureGather(uWvMap, (i + 1.0) / side, 1);
    wv_froth = mix(mix(fo.w, fo.z, f.x), mix(fo.x, fo.y, f.x), f.y) * min(w, 1.0);
    vec2 s = g.xy * (uWvBox.z * w);
    return s / (1.0 + length(s));  /* (never steeper than 45 degrees) */
}
/* what lies under the point P seen from V through the surface Nw, in place of what is seen through a still one (N), which is how the
   game draws it: the two rays bent into the water (its index 1.33) come to the bottom this far apart. Only with the picture of this
   frame's 3D. .w its share: 0 where the ray moves by less than a part of a pixel, or comes out on something standing over the water */
vec4 wv_bent(vec3 P, vec3 V, vec3 N, vec3 Nw, float px) {
#ifdef RAC_LOOK_NO_PICTURE
    return vec4(0.0);
#else
    vec2 uv;
    float deep = uMat[255].w != 0.0 && uWvLook.x > 0.0 ? sm_under(P, uv) : 1e4;
    if (deep > 1e3) return vec4(0.0);
    deep = min(deep, uWvLook.y);
    /* (less and less towards the picture's edges: beyond them there is nothing to show) */
    vec2 e = smoothstep(vec2(0.0), vec2(0.1), min(uv, 1.0 - uv));
    vec3 off = (refract(-V, Nw, 1.0 / 1.33) - refract(-V, N, 1.0 / 1.33)) * (deep * uWvLook.x * e.x * e.y);
    float w = smoothstep(0.1, 0.6, length(off) / max(px, 1e-4));
    if (w <= 0.0) return vec4(0.0);
    vec3 B = off - V * deep;                         /* (from P, on the ray the game's picture has there) */
    float dz = sm_ssr_dz(P + B, uv);
    if (dz < -1e8) return vec4(0.0);
    float below = (uSsrVP * vec4(B, 0.0)).w - dz;    /* (how far behind the water what the picture has there is) */
    return vec4(textureLod(uSsrCol, uv, 0.0).rgb, w * smoothstep(0.0, 0.1, below));
#endif
}
/* the slope the reflections and the glints see: up to 2.5 times as steep around the grid's middle (the hero), as it is some 10 units
   away. Not for wv_bent: what lies under would be torn apart */
vec2 wv_near(vec2 P, vec2 wv) {
    vec2 d = P - uWvBox.xy - 0.5 * float(textureSize(uWvMap, 0).x) / max(uWvBox.z, 1e-3);
    vec2 s = wv * (1.0 + 1.5 * min(uWvLook.w, 2.0) * exp(-dot(d, d) / 36.0));
    return s / max(1.0, length(s));
}
/* a foam's texture, 0..1 about 0.5: threads and bubbles, each octave left out where it is finer than the pixel */
float wv_lace(vec2 p, float px, float t) {
    vec2 q = p + 0.12 * vec2(sm_noise(p * 2.3 + t * 0.2), sm_noise(p * 2.3 + 17.0 - t * 0.17));  /* (drawn out, as water draws it) */
    float s = 0.5, a = 0.5, k = 7.0;
    for (int o = 0; o < 3; ++o) {
        float r = 1.0 - abs(2.0 * sm_noise(q * k + float(o) * 11.3) - 1.0);  /* (ridges: threads, not blots) */
        s += (r - 0.5) * a * (1.0 - smoothstep(0.25, 0.6, px * k));
        a *= 0.65;
        k *= 2.3;
    }
    return s;
}
/* the waves' own light: a band along the crests and the flanks, the side towards the light (to, level) the brighter one, and the foam
   the grid keeps. `lamp` the colour of the light there: its hue is kept, and it is never darker than a night's shine, or the waves
   would be as black as the water. The foam has no such floor: it is a little brighter than the water as lit (`lit`) and its sky */
void wv_crest(vec3 P, vec2 wv, vec2 to, vec3 lamp, vec3 lit, float t, float px) {
    float s = length(wv);
    if (uWvLook.w <= 0.0 || s + abs(wv_high) + wv_froth < 0.004) return;
    float lum = dot(lamp, vec3(0.3, 0.59, 0.11));
    vec3 c = (lamp + 0.02) * (clamp(lum, 0.42, 0.9) / (lum + 0.02));
    float v = max(s + 3.0 * max(wv_high, 0.0) - 0.012, 0.0);  /* (the last of a ring goes out before its texels would show) */
    float side = 0.5 - 0.5 * dot(wv, to) / max(s, 1e-3);     /* (a slope that rises away from the light faces it) */
    float band = v / (v + 0.22) * mix(0.3, 1.0, side * side);
    wv_light = c * (0.34 * band * uWvLook.w);
    if (wv_froth > 0.01) {
        /* (much foam closes up, little of it is a few threads; soft at its edges either way) */
        float d = wv_froth, cover = smoothstep(0.62 - 0.3 * d, 1.08 - 0.3 * d, wv_lace(P.xy, px, t)) * smoothstep(0.0, 0.4, d);
        vec3 f = clamp(lit, 0.0, 1.0) * 1.6 + sm_env(vec3(0.0, 0.0, 1.0), 0.5) * 0.45;
        f = mix(f, vec3(dot(f, vec3(0.3, 0.59, 0.11))), 0.6);
        wv_foam = min(0.5 * cover * uWvLook.w, 0.8);
        wv_light += min(f, vec3(0.85)) * wv_foam;
    }
    wv_light = min(wv_light, vec3(0.9));
}
/* one of several layers of water over one another (a river's two textures): each a part of the light, and what lies under left as it
   is, or the upper would put the picture in place of the lower */
void wv_layer() {
    wv_light *= 0.6;
    wv_foam *= 0.6;
    wv_under.w = 0.0;
    wv_flat = 0.0;
}
/* the water over the picture: less of what lies under where it is seen flat, and that bent */
void wv_over(inout vec3 pm, inout float as) {
    if (wv_flat > 0.0) {
        float a = as + (1.0 - as) * wv_flat;
        pm *= a / max(as, 0.02);
        as = a;
    }
    if (wv_under.w > 0.0) {
        float k = (1.0 - as) * wv_under.w;
        pm += wv_under.rgb * k;
        as += k;
    }
    if (uWvLook.w > 0.0) {
        pm = pm * (1.0 - wv_foam) + wv_light * (1.0 - 0.5 * clamp(pm, 0.0, 1.0));  /* (less on water already bright) */
        as += (1.0 - as) * wv_foam;
    }
}
#endif
)glsl";

}  // namespace rac::look::glsl

#endif  // RAC_LOOK_WATER_GLSL_H
