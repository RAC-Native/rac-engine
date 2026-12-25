// rac/look/light_glsl.h: the shared GLSL of the modern lighting on a pixel (module look, docs/graphics.md, G4 and G5): the point
// lights, what glows, the normal between the vertices. Bodies only, spliced into the fragment shader of every lit draw. From
// rac1-native's src/game/render/mrp_lighting.h, mrp_materials_glsl.inc and mrp_pixel_light_glsl.inc: with none of the hooks below
// defined, their text once preprocessed.
//
// What a head gives (rac1's names): vec3 vShWorld, sh_n (the pixel's place and normal), uShOn, uShPass, uShDebug; uPtN, uPtPos (xyz,
// the radius), uPtCol (rgb, the cube's layer and its shadow's weight; w < 0 none), uPtMap, uPtNear. The variants: SH_POINTS the world,
// SH_SPLIT the mobys, with rac/look/material_table.h's table (uEmis, uMat) and vec4 sh_ptv; SH_PIXEL the normal between the vertices
// (vec3 sh_ng, sh_nk). The hooks, for what a game has not:
//   RAC_LOOK_NO_TILES   no lights by screen tile (uPtTiles, uPtVP): every pixel walks the list, at most 32 lights
//   RAC_LOOK_NO_AIM     no aimed lights (uPtAim, uPtDown)
//   RAC_LOOK_BAKED      the list's first uPtGame lights are in the vertices' colours already (rac3)
#ifndef RAC_LOOK_LIGHT_GLSL_H
#define RAC_LOOK_LIGHT_GLSL_H

namespace rac::look::glsl {

// float sh_aim(i, l): declared before kLightPoints, in every variant
inline constexpr const char* kLightAim = R"glsl(
/* a light's aim ("aim" in an emit line, docs/lighting.md): 1 every way (w 0, the lights without it: their light as before, bit for bit),
   else the cone around its direction (w its cosine + 2), its edge softened over the cone's inner 40 %; l the unit vector to the light */
#if !defined(VULKAN) && !defined(RAC_LOOK_NO_AIM)
uniform vec4 uPtAim[96];
#endif
float sh_aim(int i, vec3 l) {
#ifdef RAC_LOOK_NO_AIM
    return 1.0;
#else
    vec4 a = uPtAim[i];
    if (a.w == 0.0) return 1.0;
    float c = a.w - 2.0;
    return smoothstep(c, c + (1.0 - c) * 0.4, dot(-l, a.xyz));
#endif
}
)glsl";

// vec3 sh_points(c): the point lights added to a lit colour
inline constexpr const char* kLightPoints = R"glsl(
vec3 sh_points(vec3 c) {
    if (uShOn == 0 || uPtN <= 0) return uShDebug == 3 && uShOn != 0 ? vec3(0.0) : c;
    vec3 add = vec3(0.0);
#ifdef RAC_LOOK_NO_TILES
    uvec4 m = uvec4(uPtN >= 32 ? 0xffffffffu : (1u << uint(uPtN)) - 1u, 0u, 0u, 0u);
#else
    vec4 cp = uPtVP * vec4(vShWorld, 1.0);  /* this pixel's tile: its lights alone */
    ivec2 ts = textureSize(uPtTiles, 0);
    vec2 t01 = cp.w > 0.0 ? cp.xy / cp.w * 0.5 + 0.5 : vec2(0.5);
    uvec4 m = texelFetch(uPtTiles, clamp(ivec2(floor(t01 * vec2(ts))), ivec2(0), ts - 1), 0);
#endif
    while ((m.x | m.y | m.z) != 0u) {
        int i;
        if (m.x != 0u) { i = findLSB(m.x); m.x &= m.x - 1u; }
        else if (m.y != 0u) { i = 32 + findLSB(m.y); m.y &= m.y - 1u; }
        else { i = 64 + findLSB(m.z); m.z &= m.z - 1u; }
        if (i >= uPtN) break;
        vec3 L = uPtPos[i].xyz - vShWorld;
        float r = uPtPos[i].w, d2 = dot(L, L);
        if (d2 >= r * r || d2 <= 0.0) continue;
        float inv_d = inversesqrt(d2), d = d2 * inv_d;
        float ndl_p = dot(sh_n, L) * inv_d;
        if (ndl_p <= 0.0) continue;
        float att = 1.0 - d / r;
#ifndef RAC_LOOK_NO_AIM
        /* aimed down (a ceiling fixture's tube or bulb): a Lambert lobe below the light, the falloff squared - a pool under it */
        att = mix(att, att * att * max(L.z * inv_d, 0.0), uPtDown[i >> 2][i & 3]);
        att *= sh_aim(i, L * inv_d);
#endif
        float sv = 1.0;
        if (uPtCol[i].w >= 0.0) {  /* the cube (the integer part) and its shadow's weight (0.05..0.95: fading in or out) */
            float layer = floor(uPtCol[i].w), kw = clamp((fract(uPtCol[i].w) - 0.05) / 0.9, 0.0, 1.0);
            /* (off the surface by 0.04 + 3 % of the distance - some 8 of the cube's texels -: a moby lying flat on the floor - the round
               plate under Novalis's yellow press - put the whole floor around it in its shadow with 0.04 alone) */
            vec3 on = sh_n;
#if defined(SH_PIXEL) && (defined(SH_POINTS) || defined(SH_SPLIT))
            if (uEmis[0].w > 0.0 && dot(sh_ng, sh_n) > 0.0) on = normalize(sh_ng);
#endif
            vec3 v = vShWorld + on * (0.04 + 0.03 * d) - uPtPos[i].xyz;
            float f = r, nn = uPtNear;
            vec3 a = abs(v);
            float z = max(max(a.x, a.y), a.z);
            float ref = 0.5 * ((f + nn) / (f - nn) - (2.0 * f * nn) / ((f - nn) * z)) + 0.5 - 0.0002;
            float o = 0.015 * z;
            sv = 0.25 * (texture(uPtMap, vec4(v + vec3(o, o, 0.0), layer), ref)
                 + texture(uPtMap, vec4(v + vec3(-o, 0.0, o), layer), ref)
                 + texture(uPtMap, vec4(v + vec3(0.0, -o, -o), layer), ref)
                 + texture(uPtMap, vec4(v + vec3(o, -o, o), layer), ref));
#if defined(SH_POINTS) || defined(SH_SPLIT)
            if (uEmis[0].w > 0.0) kw *= smoothstep(0.02, 0.2, ndl_p);
#endif
            sv = mix(1.0, sv, kw);
        }
#if defined(SH_POINTS) || defined(SH_SPLIT)
        if (uEmis[0].w > 0.0 && uPtCol[i].w >= 0.0) sh_ptv[int(uPtCol[i].w) & 3] = sv;
#endif
#ifdef RAC_LOOK_BAKED
        /* (a light the game already put in this vertex colour: only what its shadow hides taken off; another: added) */
        add += uPtCol[i].rgb * (ndl_p * att * 0.5) * (i < uPtGame ? sv - 1.0 : sv);
#else
        add += uPtCol[i].rgb * (ndl_p * att * 0.5 * sv);
#endif
    }
    if (uShDebug == 3) return add;
#ifdef RAC_LOOK_BAKED
    return max(c + add, vec3(0.0));
#else
    return c + add;
#endif
}
)glsl";

// vec3 sh_points_moby(c) (SH_SPLIT)
inline constexpr const char* kLightPointsMoby = R"glsl(
/* the mobys (SH_SPLIT, #110): the modern point lights per pixel - the lights placed by hand, per class, the beams, the automatic
   emitters. The game's own (the list's first uEmis[0].y) light the mobys already, per vertex in the skinning's record: left out.
   No cube shadows (a moby casts into them: it would shadow itself); the face normal as the world's (sh_n) */
vec3 sh_points_moby(vec3 c) {
    if (uShOn == 0 || uShPass == 1 || uPtN <= 0) return c;
    int first = int(uEmis[0].y + 0.5);
    if (first >= uPtN) return c;
    vec3 add = vec3(0.0);
#ifdef RAC_LOOK_NO_TILES
    uvec4 m = uvec4(uPtN >= 32 ? 0xffffffffu : (1u << uint(uPtN)) - 1u, 0u, 0u, 0u);
#else
    vec4 cp = uPtVP * vec4(vShWorld, 1.0);
    ivec2 ts = textureSize(uPtTiles, 0);
    vec2 t01 = cp.w > 0.0 ? cp.xy / cp.w * 0.5 + 0.5 : vec2(0.5);
    uvec4 m = texelFetch(uPtTiles, clamp(ivec2(floor(t01 * vec2(ts))), ivec2(0), ts - 1), 0);
#endif
    while ((m.x | m.y | m.z) != 0u) {
        int i;
        if (m.x != 0u) { i = findLSB(m.x); m.x &= m.x - 1u; }
        else if (m.y != 0u) { i = 32 + findLSB(m.y); m.y &= m.y - 1u; }
        else { i = 64 + findLSB(m.z); m.z &= m.z - 1u; }
        if (i >= uPtN) break;
        if (i < first) continue;
        vec3 L = uPtPos[i].xyz - vShWorld;
        float r = uPtPos[i].w, d2 = dot(L, L);
        if (d2 >= r * r || d2 <= 0.0) continue;
        float inv_d = inversesqrt(d2), d = d2 * inv_d;
        float ndl_p = dot(sh_n, L) * inv_d;
        if (ndl_p <= 0.0) continue;
        float att = 1.0 - d / r;
        att = mix(att, att * att * max(L.z * inv_d, 0.0), uPtDown[i >> 2][i & 3]);
        att *= sh_aim(i, L * inv_d);
        float sv = 1.0;
        if (uEmis[0].z > 0.0 && uPtCol[i].w >= 0.0) {  /* (Dynamic Shadows: Full: the mobys in the point lights' shadows) */
            float layer = floor(uPtCol[i].w), kw = clamp((fract(uPtCol[i].w) - 0.05) / 0.9, 0.0, 1.0);
            vec3 v = vShWorld + sh_n * (uEmis[0].z + 0.03 * d) - uPtPos[i].xyz, a = abs(v);
            float z = max(max(a.x, a.y), a.z), o = 0.015 * z, nn = uPtNear;
            float ref = 0.5 * ((r + nn) / (r - nn) - (2.0 * r * nn) / ((r - nn) * z)) + 0.5 - 0.0002;
            sv = 0.25 * (texture(uPtMap, vec4(v + vec3(o, o, 0.0), layer), ref) + texture(uPtMap, vec4(v + vec3(-o, 0.0, o), layer), ref)
                 + texture(uPtMap, vec4(v + vec3(0.0, -o, -o), layer), ref) + texture(uPtMap, vec4(v + vec3(o, -o, o), layer), ref));
            sv = mix(1.0, sv, kw);
        }
        add += uPtCol[i].rgb * (ndl_p * att * 0.5 * sv);
    }
    return c + add;
}
)glsl";

// vec3 sh_glow, sh_emissive (SH_POINTS, SH_SPLIT)
inline constexpr const char* kLightGlow = R"glsl(
/* an emissive surface's texel (its texture word's slot): the original's colour - the game's vertex colour, unshadowed - times
   the strength where the modern lighting made it darker; the texels under the threshold (the brightest channel) lit as before */
vec3 sh_glow(vec3 lit, vec3 orig, vec3 tex, vec4 e) {  /* e.x the strength (0: none), e.y the threshold */
    if (e.x <= 0.0) return lit;
    float v = max(tex.r, max(tex.g, tex.b));
    float m = e.y > 0.0 ? smoothstep(e.y - 0.04, e.y + 0.04, v) : 1.0;
    return mix(lit, max(lit, orig * e.x), m);
}
vec3 sh_emissive(vec3 lit, vec3 orig, vec3 tex, uint s) {
    if (s == 0u || uShOn == 0 || uShPass == 1 || uEmis[0].x == 0.0) return lit;
    vec4 e = uEmis[s];
    if (e.w > 0.0) return mix(lit, vec3(1.0, 0.0, 1.0), e.x);  /* the debug menu's preview */
    /* a material's slot (z its type): drawn by sh_material, its glow after it; with Surface Detail Off (uMat[0].x 0) its glow alone */
    if (e.z > 0.0 && uMat[0].x != 0.0) return lit;
    return sh_glow(lit, orig, tex, e);
}
)glsl";

// void px_world() (SH_PIXEL)
inline constexpr const char* kLightWorldNormal = R"glsl(
/* the world's normal between the vertices (vShNormalG, noperspective: as the vertices' colours are interpolated here; vShNormal the
   perspective's), after sh_prepare: for the sun's term, the point lights and the materials in place of the triangle's. The colour of the
   vertices stays as the game made it, its key light's term apart: the relighting takes that off as it is in the interpolated colour
   (sh_ng) and puts it back made on the pixel (sh_nk). model_normal: rac/scene/shaders/model_light.glsl */
void px_world() {
    sh_ng = dot(vShNormal, vShNormal) > 1e-6 ? vShNormalG : sh_n;
    sh_nk = dot(vShNormal, vShNormal) > 1e-6 ? normalize(vShNormal) : sh_n;
    if (uShOn != 0) sh_n = model_normal(vShNormal, sh_n);
}
)glsl";

}  // namespace rac::look::glsl
#endif  // RAC_LOOK_LIGHT_GLSL_H
