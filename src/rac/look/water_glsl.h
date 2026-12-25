// rac/look/water_glsl.h: the shared GLSL of water that reacts (module look; the waves themselves: module water, docs/water.md): the
// slope of the waves around the view, what lies under the water seen through them, bent, and the water less clear at a flat angle.
//
// kMatWaves goes after kMatRelief and before kMatSurface (material_glsl.h), whose water calls it. Only with RAC_LOOK_WAVES defined:
// without it the text is empty and the water as it was. What the head gives besides material_glsl.h's:
//   sampler2D uWvMap   the heights (rac::water::Waves::heights), R32F, no filter, clamped
//   vec4 uWvBox        Waves::box: the grid's corner, cells a unit, the waves' strength; w 0 (the option off, or no wave): no slope
//   vec4 uWvLook       x how much of what lies under is bent (0 none, 1 as in water), y how many units of water it is bent over at
//                      most, z how much the water hides at a flat angle (0 as the game drew it, 1 all of it at the horizon), w -
// Then, where the game puts the water over the picture, premultiplied (pm its colour times as, as its share), last of all:
//   wv_over(pm, as);
#ifndef RAC_LOOK_WATER_GLSL_H
#define RAC_LOOK_WATER_GLSL_H

namespace rac::look::glsl {

inline constexpr const char* kMatWaves = R"glsl(
#ifdef RAC_LOOK_WAVES
/* water that reacts (docs/water.md in the engine): set by sm_material's water, read by wv_over */
vec4 wv_under = vec4(0.0);  /* what lies under, seen through the waves, and its share (0: as the game draws it) */
float wv_flat = 0.0;        /* how much more the water hides, by the angle it is seen at */
/* the waves' slope (the height's gradient in world x, y) at a point; px the pixel's size in world units. A cubic B-spline over 4 x 4
   heights: a slope with no corner at the cells' edges, whose lights would show them */
vec2 wv_slope(vec2 p, float px) {
    if (uWvBox.w <= 0.0) return vec2(0.0);
    float side = float(textureSize(uWvMap, 0).x);
    vec2 q = (p - uWvBox.xy) * uWvBox.z;
    vec2 e = min(q, side - 1.0 - q) / side;
    /* (faded at the grid's edge, and where a ring is finer than some four pixels: farther off it would only glitter) */
    float w = uWvBox.w * smoothstep(0.02, 0.14, min(e.x, e.y)) * (1.0 - smoothstep(0.08, 0.3, px));
    if (w <= 0.0) return vec2(0.0);
    vec2 i = floor(q), f = q - i, g = 1.0 - f;
    vec4 a = textureGather(uWvMap, i / side), b = textureGather(uWvMap, (i + vec2(2.0, 0.0)) / side);
    vec4 c = textureGather(uWvMap, (i + vec2(0.0, 2.0)) / side), d = textureGather(uWvMap, (i + 2.0) / side);
    /* (a gather's four: w z the first row, x y the second) */
    mat4 m = mat4(vec4(a.w, a.z, b.w, b.z), vec4(a.x, a.y, b.x, b.y), vec4(c.w, c.z, d.w, d.z), vec4(c.x, c.y, d.x, d.y));
    vec4 sx = vec4(g.x * g.x * g.x, 4.0 + f.x * f.x * (3.0 * f.x - 6.0), 4.0 + g.x * g.x * (3.0 * g.x - 6.0), f.x * f.x * f.x) / 6.0;
    vec4 sy = vec4(g.y * g.y * g.y, 4.0 + f.y * f.y * (3.0 * f.y - 6.0), 4.0 + g.y * g.y * (3.0 * g.y - 6.0), f.y * f.y * f.y) / 6.0;
    vec4 tx = vec4(-g.x * g.x, f.x * (3.0 * f.x - 4.0), g.x * (4.0 - 3.0 * g.x), f.x * f.x) * 0.5;
    vec4 ty = vec4(-g.y * g.y, f.y * (3.0 * f.y - 4.0), g.y * (4.0 - 3.0 * g.y), f.y * f.y) * 0.5;
    vec2 s = vec2(dot(tx, m * sy), dot(sx, m * ty)) * (uWvBox.z * w);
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
}
#endif
)glsl";

}  // namespace rac::look::glsl

#endif  // RAC_LOOK_WATER_GLSL_H
