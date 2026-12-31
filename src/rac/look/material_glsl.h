// rac/look/material_glsl.h: the shared GLSL of the surface materials (module look, docs/graphics.md, G6): metal, wet, puddle, lava,
// water, mud, quicksand, grass and glass on the textures a level's light file names (rac/look/look.h). From rac1-native's
// src/game/render/mrp_materials_glsl.inc: with none of the hooks below defined, its text once preprocessed.
//
// In this order, the lighting's variants only (SH_POINTS the world, SH_SPLIT the mobys): kMatCommon, kMatSky, kMatLight, kMatPicture,
// the game's water reflection or kMatWaterSky, kMatShimmer, kMatRelief, kMatGrass, kMatSurface (and before it, for a game whose water
// reacts, water_glsl.h's kMatWaves). Then, for a texel of slot s:
//   st  = sh_mat_uv(st, s)                               before the texture is read
//   lit = sh_emissive(lit, orig, tex, s)                 light_glsl.h
//   lit = sh_material(lit, orig, tex, light, s)
//   o = sh_glass(vec4(lit, alpha), s)                    the mobys only: a pane's reflection, and its alpha
//
// What a head gives (rac1's names): what light_glsl.h needs; sh_vis, sh_state (the sun's visibility), uShSun, uShSunK, uShKey,
// uShStrength, uShCam; the slots' table (material_table.h); vec4 uSsrSky (the reflections' sky colour). SH_MOBY with SH_PIXEL: the
// mobys' metal on the smooth normal ("pixel" in a line). The hooks, for what a game has not:
//   RAC_LOOK_NO_TILES     as in light_glsl.h
//   RAC_LOOK_NO_SKY       no grid of the roofs (uMatSky): the rain's rings everywhere
//   RAC_LOOK_NO_PICTURE   no picture of the last frame (uSsrVP, uSsrZ, uSsrCol, uSsrDepth): the sky's colour in its place
//   RAC_LOOK_WAVES        the water takes the waves of what moves in it: water_glsl.h, whose head it needs
#ifndef RAC_LOOK_MATERIAL_GLSL_H
#define RAC_LOOK_MATERIAL_GLSL_H

namespace rac::look::glsl {

inline constexpr const char* kMatCommon = R"glsl(
/* the surface materials (docs/materials.md): a slot's type in uEmis[s].z, its parameters (the defaults filled in) in uMat[s].xyz */
/* a cell's random value in [0, 1): integer arithmetic on the point (16ths of a unit: the callers' points are whole cells and their
   offsets), exact on every GPU - the floating-point hash it replaces lost its low bits differently per driver (radeonsi's OpenGL
   and RADV's Vulkan put the puddles in different places) */
float sm_hash(vec2 p) {
    uvec2 c = uvec2(ivec2(floor(p * 16.0)));
    uint h = c.x * 0x8da6b343u ^ c.y * 0xd8163841u;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return float(h >> 8) * (1.0 / 16777216.0);
}
float sm_noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(sm_hash(i), sm_hash(i + vec2(1.0, 0.0)), u.x), mix(sm_hash(i + vec2(0.0, 1.0)), sm_hash(i + vec2(1.0, 1.0)), u.x), u.y);
}
/* the options (uMat[255]): z Grass (x, y unused); w 1 when the picture of the 3D is this frame's (the seas drawn after it) */
int sm_type(uint s) {
    if (s == 0u || uShOn == 0 || uShPass != 0 || uEmis[s].w > 0.0) return 0;
    int ty = int(uEmis[s].z + 0.5);
    if (ty == 8) return uMat[255].z > 0.0 ? ty : 0;  /* grass: its own option */
    if (uMat[0].x == 0.0) return 0;
    return ty;
}
/* lava, mud, quicksand: the texture pushed slowly to and fro by broad waves across the world (bounded: the texture's wrap left alone) */
vec2 sh_mat_uv(vec2 st, uint s) {
    int ty = sm_type(s);
    if (ty != 4 && ty != 6 && ty != 7) return st;
    float flow = ty == 4 ? 1.0 : ty == 6 ? uMat[s].y : uMat[s].x;
    float t = uMat[0].y * (ty == 4 ? 1.0 : 0.3);
    vec2 p = vShWorld.xy;
    vec2 d = vec2(sin(p.y * 0.21 + t * 0.6) + 0.5 * sin(p.x * 0.37 - t * 0.43), cos(p.x * 0.19 + t * 0.5) + 0.5 * cos(p.y * 0.31 + t * 0.71));
    return st + d * ((ty == 4 ? 0.02 : 0.012) * flow);
}
/* three crossing wave trains (the height's gradient in world x, y; z is up), on the faces turned up */
vec3 sm_waves(vec3 n, vec3 P, float amt, float t) {
    vec2 d1 = vec2(0.8, 0.6), d2 = vec2(-0.447, 0.894), d3 = vec2(0.196, -0.981);
    vec2 g = d1 * (0.065 * cos(dot(d1, P.xy) * 1.3 + t * 1.7));
    g += d2 * (0.063 * cos(dot(d2, P.xy) * 2.1 - t * 2.3));
    g += d3 * (0.055 * cos(dot(d3, P.xy) * 3.7 + t * 3.1));
    g += vec2(sm_noise(P.xy * 2.3 + t * 0.6) - 0.5, sm_noise(P.xy * 2.3 - t * 0.5 + 9.1) - 0.5) * 0.12;
    return normalize(n - vec3(g, 0.0) * (amt * smoothstep(0.3, 0.7, n.z)));
}
/* the same waves seen by a pixel covering px world units of the water (the point's fwidth): each train - and the noise - faded where it is
   finer than about three pixels a wave (gone at two: past it a train only sparkles from one frame to the next as it scrolls, far away and at
   grazing angles); .w the share of the waves' slope faded (the glint widened by it, so that the far water keeps a soft sheen, not a sparkle) */
vec4 sm_waves_aa(vec3 n, vec3 P, float amt, float t, float px) {
    vec2 d1 = vec2(0.8, 0.6), d2 = vec2(-0.447, 0.894), d3 = vec2(0.196, -0.981);
    /* (cycles a unit: 1.3, 2.1, 3.7 radians / 2 pi; the noise's 2.3 cells a unit) */
    vec4 w = 1.0 - smoothstep(vec4(0.15), vec4(0.45), px * vec4(0.207, 0.334, 0.589, 1.15));
    vec2 g = d1 * (0.065 * w.x * cos(dot(d1, P.xy) * 1.3 + t * 1.7));
    g += d2 * (0.063 * w.y * cos(dot(d2, P.xy) * 2.1 - t * 2.3));
    g += d3 * (0.055 * w.z * cos(dot(d3, P.xy) * 3.7 + t * 3.1));
    if (w.w > 0.0) g += vec2(sm_noise(P.xy * 2.3 + t * 0.6) - 0.5, sm_noise(P.xy * 2.3 - t * 0.5 + 9.1) - 0.5) * (0.12 * w.w);
    float lost = 1.0 - dot(w, vec4(0.065, 0.063, 0.055, 0.035)) / 0.218;
    return vec4(normalize(n - vec3(g, 0.0) * (amt * smoothstep(0.3, 0.7, n.z))), lost);
}
)glsl";

inline constexpr const char* kMatSky = R"glsl(
/* the sky (the ambient particles' sky grid, docs/particles.md, Under a roof): 1 under the open sky, 0 under a roof - the rain's rings
   only where it rains. Its window's heights, then a row: x, y its corner, the squares' size, 1 when on (no texture: 1) */
#ifdef RAC_LOOK_NO_SKY
float sm_sky(vec3 p) { return 1.0; }
#else
#ifdef VULKAN
layout(set = 1, binding = 6) uniform sampler2D uMatSky;
#else
layout(binding = 30) uniform sampler2D uMatSky;
#endif
float sm_sky(vec3 p) {
    ivec2 n = textureSize(uMatSky, 0);
    if (n.y < 2) return 1.0;
    n.y -= 1;
    vec4 w = vec4(texelFetch(uMatSky, ivec2(0, n.y), 0).r, texelFetch(uMatSky, ivec2(1, n.y), 0).r, texelFetch(uMatSky, ivec2(2, n.y), 0).r,
                  texelFetch(uMatSky, ivec2(3, n.y), 0).r);
    if (w.w < 0.5 || w.z <= 0.0) return 1.0;
    vec2 g = (p.xy - w.xy) / w.z - 0.5;
    ivec2 i0 = ivec2(floor(g));
    vec2 f = g - vec2(i0);
    vec4 o;
    for (int k = 0; k < 4; ++k) {
        ivec2 c = i0 + ivec2(k & 1, k >> 1);
        float h = (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, n))) ? -1.0e6 : texelFetch(uMatSky, c, 0).r;
        o[k] = smoothstep(h - 0.25, h + 0.25, p.z + 0.75);
    }
    return mix(mix(o.x, o.y, f.x), mix(o.z, o.w, f.x), f.y);
}
#endif
)glsl";

inline constexpr const char* kMatLight = R"glsl(
/* rain: rings spreading from random points, two layers of cells */
vec3 sm_rain(vec3 n, vec3 P, float t, float k) {
    vec2 g = vec2(0.0);
    for (int l = 0; l < 2; ++l) {
        vec2 q = P.xy * 1.6 + vec2(float(l) * 0.37, float(l) * 0.71);
        vec2 c = floor(q);
        float ph = fract(t * 0.9 + sm_hash(c + float(l) * 17.0));
        vec2 v = q - (c + 0.25 + 0.5 * vec2(sm_hash(c + 3.1), sm_hash(c + 7.7)));
        float d = length(v);
        float x = (d - ph * 0.6) * 18.0;
        g += (d > 1e-4 ? v / d : vec2(0.0)) * (cos(x * 3.0) * exp(-x * x) * (1.0 - ph) * 0.6);
    }
    return normalize(n - vec3(g, 0.0) * (k * smoothstep(0.6, 0.9, n.z)));
}
/* the specular of the sun (where it is not in shadow) and of the point lights of the pixel's tile: Blinn-Phong with an exponent from a
   GGX-like roughness, energy-normalised, Schlick's Fresnel */
#ifndef RAC_LOOK_SCENE
vec3 sm_spec(vec3 N, vec3 V, float rough, vec3 F0) {
    float r = clamp(rough, 0.03, 1.0);
    float pw = clamp(2.0 / (r * r * r * r) - 2.0, 1.0, 4096.0);
    float norm = (pw + 8.0) / 25.1327;
    vec3 sum = vec3(0.0);
    if (uShKey.w >= 0.0 && uShSunK > 0.0) {
        vec3 H = normalize(uShSun + V);
        float ndl = max(dot(N, uShSun), 0.0), ndh = max(dot(N, H), 0.0), vdh = max(dot(V, H), 0.0);
        float vis = clamp(1.0 - (1.0 - sh_vis) / max(uShStrength, 0.01), 0.0, 1.0);
        vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
        sum += uShKey.rgb * (255.0 / 128.0) * (uShSunK * vis * norm * pow(ndh, pw) * ndl) * F;
    }
    if (uPtN > 0) {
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
            vec3 L = uPtPos[i].xyz - vShWorld;
            float rr = uPtPos[i].w, d2 = dot(L, L);
            if (d2 >= rr * rr || d2 <= 0.0) continue;
            float inv_d = inversesqrt(d2);
            L *= inv_d;
            float ndl = dot(N, L);
            if (ndl <= 0.0) continue;
            float att = (1.0 - d2 * inv_d / rr) * sh_aim(i, L);
            vec3 H = normalize(L + V);
            float ndh = max(dot(N, H), 0.0), vdh = max(dot(V, H), 0.0);
            vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
            float sv = uEmis[0].w > 0.0 && uPtCol[i].w >= 0.0 ? sh_ptv[int(uPtCol[i].w) & 3] : 1.0;
            sum += uPtCol[i].rgb * (sv * 0.5 * att * att * norm * pow(ndh, pw) * ndl) * F;
        }
    }
    return sum;
}
#endif
/* what a reflection sees where nothing is found: the level's sky above, its shade below, softer with the roughness */
vec3 sm_env(vec3 R, float rough) {
    float up = clamp(R.z * (2.0 - rough) + 0.25, 0.0, 1.0);
    return uSsrSky.rgb * mix(0.3, 1.0, up * up * (3.0 - 2.0 * up));
}
)glsl";

inline constexpr const char* kMatPicture = R"glsl(
#ifdef RAC_LOOK_NO_PICTURE
float sm_ssr_dz(vec3 q, out vec2 uv) { uv = vec2(-1.0); return -1e9; }
vec3 sm_ssr(vec3 P, vec3 R, vec3 miss, float blur, bool metal) { return miss; }
#else
/* High: the reflection from the last frame's picture (its depth marched along the ray in world space, reprojected with its own view;
   the first step behind the picture's surface refined by halves); `miss` where the ray leaves the picture or passes behind an object */
float sm_ssr_dz(vec3 q, out vec2 uv) {
    vec4 c = uSsrVP * vec4(q, 1.0);
    uv = c.w > 0.01 ? c.xy / c.w * 0.5 + 0.5 : vec2(-1.0);
    if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) return -1e9;
    float d = textureLod(uSsrDepth, uv, 0.0).r;
    if (d >= 1.0) return -1e9;
    return c.w - uSsrZ.y / ((d * 2.0 - 1.0) - uSsrZ.x);  /* > 0: the ray behind the picture's surface (clip w: the depth along the view) */
}
/* `metal`: the hit kept only where the ray passes within some 0.2 units of the old picture's surface, faded out by twice that (the
   puddles' and the water's test - 0.3 + 5 % of the distance, faded to three times it - took rays passing well behind an object as hits:
   on a polished metal the mirror smeared and jumped from frame to frame, #102 batch 1); `blur` (0 sharp, 1) spreads the picture read */
vec3 sm_ssr(vec3 P, vec3 R, vec3 miss, float blur, bool metal) {
    if (uMat[0].x < 1.5 || uMat[0].w == 0.0) return miss;
    float t0 = 0.0, t = 0.2;
    vec2 uv;
    for (int i = 0; i < 24; ++i) {
        float dz = sm_ssr_dz(P + R * t, uv);
        if (uv.x < 0.0) return miss;
        if (dz > 0.0) {
            for (int k = 0; k < 5; ++k) {
                float tm = 0.5 * (t0 + t);
                if (sm_ssr_dz(P + R * tm, uv) > 0.0) t = tm;
                else t0 = tm;
            }
            dz = sm_ssr_dz(P + R * t, uv);
            if (uv.x < 0.0) return miss;
            float th = metal ? 0.15 + 0.02 * t : 0.3 + 0.05 * t;  /* (behind an object rather than on its surface: faded out, not cut) */
            vec2 e = smoothstep(vec2(0.0), vec2(0.08), uv) * smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);
            vec3 col = textureLod(uSsrCol, uv, 0.0).rgb;
            if (blur > 0.0) {  /* four more taps around the hit, farther apart the rougher and the longer the ray */
                float r = blur * clamp(0.004 * t, 0.001, 0.012);
                col = (col + textureLod(uSsrCol, clamp(uv + vec2(r, 0.0), 0.0, 1.0), 0.0).rgb + textureLod(uSsrCol, clamp(uv - vec2(r, 0.0), 0.0, 1.0), 0.0).rgb
                       + textureLod(uSsrCol, clamp(uv + vec2(0.0, r), 0.0, 1.0), 0.0).rgb + textureLod(uSsrCol, clamp(uv - vec2(0.0, r), 0.0, 1.0), 0.0).rgb) * 0.2;
            }
            return mix(miss, col, e.x * e.y * (1.0 - smoothstep(th, (metal ? 2.0 : 3.0) * th, dz)));
        }
        t0 = t;
        t = t * 1.25 + 0.15;
    }
    return miss;
}
#endif
)glsl";

inline constexpr const char* kMatWaterSky = R"glsl(
/* the water's reflection of a game without one of its own (rac1's: mrp_reflect.cpp's cube map and planar view): the sky's colour */
vec3 sm_refl_dbg = vec3(-1.0);
vec3 sm_water_refl(vec3 P, vec3 N, vec3 Nw, vec3 miss) { return miss; }
)glsl";

inline constexpr const char* kMatShimmer = R"glsl(
/* High: lava's heat shimmer - the last frame's picture around the pixel, displaced by a rising noise */
vec3 sm_shimmer(vec3 c, vec3 P, float t) {
#ifdef RAC_LOOK_NO_PICTURE
    return c;
#else
    if (uMat[0].x < 1.5 || uMat[0].w == 0.0) return c;
    vec4 q = uSsrVP * vec4(P, 1.0);
    if (q.w <= 0.01) return c;
    vec2 uv = q.xy / q.w * 0.5 + 0.5;
    vec2 o = vec2(sm_noise(P.xy * 1.7 + vec2(0.0, -t * 1.9)) - 0.5, sm_noise(P.xy * 1.3 + vec2(t * 1.3, 5.0)) - 0.5) * 0.014;
    return mix(c, textureLod(uSsrCol, clamp(uv + o, vec2(0.0), vec2(1.0)), 0.0).rgb, 0.35);
#endif
}
)glsl";

inline constexpr const char* kMatRelief = R"glsl(
/* ---- Surface Detail's lava and quicksand relief, and the water's depth under it ---- */
/* a value noise and its gradient */
vec3 sm_noised(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);
    float a = sm_hash(i), b = sm_hash(i + vec2(1.0, 0.0)), c = sm_hash(i + vec2(0.0, 1.0)), d = sm_hash(i + vec2(1.0, 1.0));
    float k = a - b - c + d;
    return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));
}
/* two procedural normal maps scrolling across each other (two octaves each): the surface's height's gradient in world x, y; pp the pixel's
   size in p's units: each octave faded where its cells are finer than about two pixels (gone past 0.7 cells a pixel: it only sparkled from
   frame to frame as it scrolled, far away and at grazing angles), .z the share of the slope faded */
vec3 sm_wgrad(vec2 p, float t, float pp) {
    /* (cells a unit of p: 0.55, 1.265, 1.4, 2.94) */
    vec4 w = 1.0 - smoothstep(vec4(0.3), vec4(0.7), pp * vec4(0.55, 1.265, 1.4, 2.94));
    vec2 q1 = p * 0.55 + vec2(0.31, 0.12) * t;
    vec2 g1 = sm_noised(q1).yz * (0.55 * w.x) + (w.y > 0.0 ? sm_noised(q1 * 2.3 + 5.1).yz * (0.44 * w.y) : vec2(0.0));
    mat2 R = mat2(0.8, 0.6, -0.6, 0.8);
    vec2 q2 = R * (p * 1.4) + vec2(-0.21, 0.33) * (t * 1.3);
    vec2 g2 = sm_noised(q2).yz * (1.4 * w.z) + (w.w > 0.0 ? sm_noised(q2 * 2.1 + 1.3).yz * (0.9 * w.w) : vec2(0.0));
    float lost = 1.0 - dot(w, vec4(0.275, 0.22, 0.308, 0.198)) / 1.001;
    return vec3(g1 * 0.5 + (transpose(R) * g2) * 0.22, lost);
}
/* the 3D's depth under a point (the picture: its view-depth less the point's; 1e4 none - the sky, off the picture, or the
   last frame's picture holding the surface itself, the world's water) and its place in the picture */
float sm_under(vec3 P, out vec2 uv) {
    uv = vec2(-1.0);
    if (uMat[0].w == 0.0) return 1e4;
    float dz = sm_ssr_dz(P, uv);
    if (dz < -1e8) return 1e4;
    float d = -dz;
    if (uMat[255].w == 0.0 && d < 0.03) return 1e4;
    return max(d, 0.0);
}
/* Surface Detail's water standing for what lies under it (0..1; kV7Fs: the sea put over its texture's average colour there, opaque at 1,
   not over what the game draws behind it): set by sm_material's water */
float sm_w_open = 0.0;
)glsl";

inline constexpr const char* kMatGrass = R"glsl(
/* ---- Options > Graphics > Grass on the tfrags with the `grass` material: Low's relief (sm_grass_detail) and High's shells (sm_grass;
   uShell k + 256 n), with the stencil's mask of where the grass is the ground seen (sm_grass_probe, uShell < 0). uMat[s]: height,
   density, bend; uMat2[255]: the wind, the distance; uMat2[0] the hero ---- */
/* the blades' field (a cell's blade: its offset, height 0.45..1; the wind's lean, Ratchet's push): the blade's height at a point (0 none) */
vec2 sm_grass_bend(vec3 P, vec4 m) {
    vec4 w = uMat2[255], hero = uMat2[0];
    float t = uMat[0].y;
    vec2 bend = w.xy * (0.35 + 0.25 * sin(t * 1.7 + dot(P.xy, vec2(0.6, 0.4)))) * m.z;
    if (hero.w > 0.0) {  /* pushed away from Ratchet's feet */
        vec2 d = P.xy - hero.xy;
        float r = length(d);
        float near = (1.0 - smoothstep(0.25, 1.1, r)) * (1.0 - smoothstep(0.4, 1.4, abs(P.z - hero.z)));
        bend += (r > 1e-3 ? d / r : vec2(0.0)) * (near * 1.5 * m.z);
    }
    return bend;
}
/* Low: no geometry - the ground's texel darkened between the blades and lit on their tips, the relief turned by the sun, as a detail
   normal map would; faded with the distance as the shells */
vec3 sm_grass_detail(vec3 lit, uint s) {
    vec4 m = uMat[s];
    vec3 P = vShWorld;
    float fade = 1.0 - smoothstep(uMat2[255].z * 0.6, uMat2[255].z, length(uShCam - P));
    if (fade <= 0.0) return lit;
    vec2 base = (P.xy - sm_grass_bend(P, m) * 0.15) * m.y;
    vec2 fq = fwidth(base);
    fade *= 1.0 - smoothstep(0.25, 0.6, max(fq.x, fq.y));  /* (a blade under a couple of pixels: the relief faded, not aliased) */
    if (fade <= 0.0) return lit;
    /* two grids of thin blades, the second turned and finer: no regular pattern; h the tallest blade's height here, g its slope */
    float h = 0.0;
    vec2 g = vec2(0.0);
    for (int l = 0; l < 2; ++l) {
        vec2 q = l == 0 ? base : mat2(0.6, -0.8, 0.8, 0.6) * base * 1.7 + 3.1;
        vec2 cell = floor(q), f = fract(q) - 0.5;
        vec2 jit = vec2(sm_hash(cell + 0.37 + float(l)), sm_hash(cell + 7.1 + float(l))) - 0.5;
        vec2 dir = normalize(vec2(sm_hash(cell + 5.3), sm_hash(cell + 2.9)) - 0.5 + 1e-4);
        vec2 d = f - jit * 0.6;
        vec2 e = vec2(dot(d, dir), dot(d, vec2(-dir.y, dir.x)));  /* (along and across the blade: thin) */
        float hr = 0.4 + 0.6 * sm_hash(cell + 3.3 + float(l));
        float b = hr * (1.0 - smoothstep(0.0, 0.32, length(e * vec2(1.0, 3.0))));
        if (b > h) {
            h = b;
            g = d * (hr * 2.0);
        }
    }
    vec3 n = normalize(vec3(-g, 1.0));
    float sun = uShKey.w >= 0.0 ? uShSunK * (dot(n, uShSun) - uShSun.z) : 0.0;  /* (the relief's light against the flat ground's) */
    return lit * mix(1.0, (0.96 + 0.3 * (h - 0.15)) * (1.0 + 0.3 * sun), fade);  /* (the mean kept: the palette the texture's) */
}
/* High: shell k of n at this pixel - the factor of the blade's colour there (darker roots, lighter tips), -1 where no blade is (the
   pixel discarded). The blades are Low's own (its first grid: the same cells, offsets, directions and heights), so a shell grows from
   a tuft the relief already shows and fading it leaves the relief alone; past 30 % of the distance they get shorter and fewer, per
   pixel, until none at the distance or where a blade would be under a pixel (no edge where the shells end) */
float sm_grass(uint s, int k, int n) {
    if (sm_type(s) != 8) return -1.0;
    vec4 m = uMat[s], w = uMat2[255];
    float h = float(k) / float(n);
    vec3 P = vShWorld;
    vec2 q = (P.xy - sm_grass_bend(P, m) * (0.15 + m.x * h * h * 3.0)) * m.y;
    vec2 fq = fwidth(q);
    float fade = (1.0 - smoothstep(w.z * 0.3, w.z, length(uShCam - P))) * (1.0 - smoothstep(0.2, 0.55, max(fq.x, fq.y)));
    if (fade <= 0.0) return -1.0;
    vec2 cell = floor(q), f = fract(q) - 0.5;
    if (sm_hash(cell + 11.3) > 0.8 * fade) return -1.0;  /* (fewer with the distance: 80 % of the relief's tufts near the camera) */
    vec2 jit = vec2(sm_hash(cell + 0.37), sm_hash(cell + 7.1)) - 0.5;
    vec2 dir = normalize(vec2(sm_hash(cell + 5.3), sm_hash(cell + 2.9)) - 0.5 + 1e-4);
    vec2 d = f - jit * 0.6;
    vec2 e = vec2(dot(d, dir), dot(d, vec2(-dir.y, dir.x)));
    float hr = (0.4 + 0.6 * sm_hash(cell + 3.3)) * (0.35 + 0.65 * fade);  /* (Low's height; shorter with the distance) */
    if (h > hr) return -1.0;
    if (length(e * vec2(1.0, 1.6)) > 0.36 * (1.0 - h / hr) + 0.05) return -1.0;  /* (narrow, tapering to the tip) */
    return mix(0.97, 1.16, h / hr) * mix(0.94, 1.06, sm_hash(cell + 9.9));
}
/* the stencil's mask under the shells, drawn in the world's order before them: probe -1 the grass (stencil 1), -2 the grass blended,
   -3 the other tfrags (stencil 0: the dirt path over the meadow), -4 the others blended - a blended draw covers as much of the pixel as
   its alpha (cov), dithered on the screen. False: the pixel left as it is (discarded) */
bool sm_grass_probe(uint s, float cov, int probe) {
    int p = -probe;
    if ((sm_type(s) == 8) != (p <= 2)) return false;
    if (p == 2 || p == 4) return cov > fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    return true;
}
)glsl";

inline constexpr const char* kMatSurface = R"glsl(
/* a material's texel: lit the texel as lit (after the emissive), orig as the original lighting shows it (the game's vertex colour,
   unshadowed), tex the texel, light the lit vertex colour (x 255 / 128: 1 the texture as painted) */
vec3 sm_material(vec3 lit, vec3 orig, vec3 tex, vec3 light, uint s, int ty) {
    vec4 m = uMat[s];
    float t = uMat[0].y, rain = uMat[0].z;
    vec3 P = vShWorld, N = sh_n, V = normalize(uShCam - P);
    vec3 A = clamp(tex * (255.0 / 128.0), 0.0, 1.0);
    vec3 L = clamp(light, 0.0, 1.5);
    float ndv = max(dot(N, V), 0.0);
    vec3 R = reflect(-V, N);
    if (ty == 9) return lit;  /* (glass: sh_glass, once the alpha is known) */
    if (ty == 8) return sm_grass_detail(lit, s);  /* (Low: the blades as a detail relief of the ground; High's shells over it) */
    if (ty == 1) {  /* metal: a roughness (0 a mirror .. 1 brushed), b strength */
        float r = clamp(m.x, 0.03, 1.0), gloss = 1.0 - r;
        vec3 F0 = mix(vec3(0.04), A, 0.85);
        vec3 Fv = F0 + (1.0 - F0) * pow(1.0 - ndv, 5.0);
        /* what it mirrors: the sky above and the ground's shade below, its horizon sharper the more polished it is (at most four
           times: the faces are flat, and a sharper horizon flipped whole faces between the sky and the ground as they turned); on
           High the last frame's picture along the reflected ray, from roughness 0.45 down (crisp only toward 0.05, blurred above: a
           crisp mirror from 0.4 down showed every flaw of the old picture, #102 batch 1) - not on a moby: the old picture holds the
           moby itself where it was a frame before (a spinning bolt mirrored its own last pose) */
        float up = clamp(R.z * mix(1.0, 4.0, gloss * gloss) + 0.5, 0.0, 1.0);
        vec3 env = uSsrSky.rgb * mix(0.25, 1.15, up * up * (3.0 - 2.0 * up)) * L;
#ifndef SH_MOBY
        if (gloss > 0.55) env = mix(env, sm_ssr(P + N * 0.03, R, env, smoothstep(0.05, 0.45, r), true), smoothstep(0.55, 0.95, gloss));
#endif
        /* polished: less of the painted (diffuse) colour, more mirror; the mirror dimmed where the sun does not reach (its shadow, with
           the occlusion drawn after: the metals stayed as bright in the shadow as in the sun, #102 batch 1) */
        float sun = sh_state.w > 0.0 ? sh_state.x : 1.0;
        sun *= mix(1.0, smoothstep(-0.2, 0.2, dot(N, uShSun)), uShKey.w >= 0.0 ? uShSunK : 0.0);  /* (and on the faces turned from the sun) */
#if defined(SH_MOBY) && defined(SH_PIXEL)
        /* (c below 0: a line's leather, -c its roughness and d its strength) one texture for fur, cloth, hide and straps: the dark
           texels of little colour are the hide and the rubber, a sheen of the light's own colour over them, wider toward the edges;
           the rest is the metal below */
        if (m.z < 0.0) {
            vec3 c = lit * (1.0 - m.y * mix(0.25, 0.55, gloss)) +
                     m.y * (sm_spec(N, V, r, F0) + env * Fv * mix(0.35, 1.5, gloss * gloss) * mix(0.35, 1.0, sun));
            float ah = max(A.r, max(A.g, A.b)), al = min(A.r, min(A.g, A.b));
            float hide = (1.0 - smoothstep(0.45, 0.62, (ah - al) / max(ah, 0.04))) * smoothstep(0.1, 0.18, ah) * (1.0 - smoothstep(0.42, 0.6, ah));
            /* (the painted creases and grain as a relief: they break the sheen up. Not the near black, a pupil or a deep shade, nor a
               steep edge, where two parts meet in the texture: the pupil's rim glittered) */
            vec3 sx = dFdx(P), sy = dFdy(P), rx = cross(sy, N), ry = cross(N, sx);
            float h = dot(A, vec3(0.3, 0.6, 0.1)), det = dot(sx, rx);
            vec3 slope = (dFdx(h) * rx + dFdy(h) * ry) * (sign(det) / max(abs(det), 1e-12));
            hide *= 1.0 - smoothstep(5.0, 14.0, length(slope));
            vec3 Nh = normalize(N - 0.03 * hide * slope);
            float Fh = 0.06 + 0.6 * pow(1.0 - clamp(dot(Nh, V), 0.0, 1.0), 4.0);
            return mix(c, lit + m.w * (sm_spec(Nh, V, -m.z, vec3(0.08)) + sm_env(reflect(-V, Nh), -m.z) * L * (Fh * mix(0.5, 1.0, sun))), hide);
        }
        /* (c 1: a line's pixel metal, on the smooth normal) what a polished metal mirrors: the sky, brightest toward the horizon, over
           the ground, darkest right under it - the edge that reads as metal; the brightest part eased, never a flat white */
        if (m.z > 0.0) {
            float g2 = gloss * gloss, w = mix(0.7, 0.16, g2);
            /* (paint is no metal: a strong colour keeps itself, with a little of the shine - or, c above 1, under a coat of lacquer that
               shines without a colour of its own, `coat`) */
            float ah = max(A.r, max(A.g, A.b)), al = min(A.r, min(A.g, A.b)), paint = smoothstep(0.45, 0.75, (ah - al) / max(ah, 0.01));
            float coat = paint * (m.z - 1.0);
            F0 = mix(F0, vec3(0.08), coat);
            Fv = F0 + (1.0 - F0) * pow(1.0 - ndv, 5.0);
            vec3 above = uSsrSky.rgb * mix(1.45, 0.8, smoothstep(0.0, 0.9, R.z));
            vec3 below = uSsrSky.rgb * mix(0.14, 0.5, smoothstep(0.05, 0.95, -R.z));
            vec3 em = mix(below, above, smoothstep(-w, w, R.z)) * L * Fv * (mix(0.5, 1.5, g2) * mix(0.45, 1.0, sun));
            float k = m.y * mix(1.0, 0.25, paint - coat);
            vec3 c = lit * (1.0 - k * mix(0.3, 0.6, gloss) * (1.0 - coat)) + k * (sm_spec(N, V, r, F0) + em);
            float top = max(c.r, max(c.g, c.b)), ex = max(top - 0.8, 0.0);  /* (the colour kept: one factor) */
            return c * ((min(top, 0.8) + ex / (1.0 + 4.0 * ex)) / max(top, 0.001));
        }
#endif
        vec3 mirror = env * Fv * mix(0.35, 1.5, gloss * gloss) * mix(0.35, 1.0, sun);
        return lit * (1.0 - m.y * mix(0.25, 0.55, gloss)) + m.y * (sm_spec(N, V, r, F0) + mirror);
    }
    if (ty == 2 || ty == 3) {  /* wet: a wetness, b roughness; puddle: a coverage, b the noise's scale, c wetness */
        float wet = ty == 2 ? m.x : m.z, rough = ty == 2 ? m.y : 0.4;
        float Fw = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);
        vec3 base = lit * (1.0 - 0.4 * wet) + wet * (sm_spec(N, V, rough, vec3(0.04)) + sm_env(R, rough) * L * (Fw * 0.8));
        if (ty == 2) return base;
        float n = sm_noise(P.xy * m.y) * 0.65 + sm_noise(P.xy * (m.y * 2.7) + 7.3) * 0.35;
        float mask = smoothstep(1.0 - m.x - 0.04, 1.0 - m.x + 0.04, n) * smoothstep(0.85, 0.97, N.z);
        if (mask <= 0.0) return base;
        vec3 Np = sm_waves(N, P, 0.05, t);
        if (rain > 0.0) Np = sm_rain(Np, P, t, rain * 0.6 * sm_sky(P));
        vec3 Rp = reflect(-V, Np);
        float F = mix(0.15, 0.9, pow(1.0 - max(dot(Np, V), 0.0), 4.0));
        vec3 refl = sm_ssr(P + N * 0.03, Rp, sm_env(Rp, 0.05) * L, 0.0, false);
        vec3 pud = lit * (0.4 * (1.0 - F)) + refl * F + sm_spec(Np, V, 0.06, vec3(0.02));
        return mix(base, pud, mask);
    }
    /* the slow relief of lava's crust and of quicksand: two normal maps scrolling slowly in world space, faded where finer than the pixel
       (up where the surface lies flat) */
    vec2 fwp = fwidth(P.xy);
    float px = max(fwp.x, fwp.y);
    if (ty == 4 || ty == 7) {
        vec3 gw = sm_wgrad(P.xy * 1.5, t * (ty == 4 ? 0.12 : 0.05), px * 1.5);
        N = normalize(N - vec3(gw.xy * 0.1, 0.0) * smoothstep(0.3, 0.7, N.z));
        R = reflect(-V, N);
        ndv = max(dot(N, V), 0.0);
    }
    if (ty == 4) {  /* lava: a strength, b pulse, c threshold; emissive by nature, a slow pulse across the world; its relief lit by the sun */
        float pulse = 1.0 + m.y * sin(t * 0.8 + sm_noise(P.xy * 0.08) * 6.2832);
        float v = max(tex.r, max(tex.g, tex.b)), th = m.z;
        float k = th > 0.0 ? smoothstep(th - 0.04, th + 0.04, v) : 1.0;
        vec3 c = lit * (0.85 + 0.3 * clamp(dot(N, normalize(uShSun + vec3(0.0, 0.0, 0.5))), 0.0, 1.0));
        c = mix(c, max(c, orig * (m.x * pulse)), k);
        return sm_shimmer(c, P, t);
    }
    if (ty == 5) {  /* water: a strength, b ripples; on top of the game's own water (its scrolling and colours kept) */
        /* (the ripples faded where they are finer than the pixel - far away, at grazing angles - and the glint widened by what they lost:
           drawn whole, the far sea sparkled from frame to frame, Pokitaru's patches of tagged sea around its islands worst. The
           reflection: Water Reflections' cube map or planar view, sm_water_refl - no longer the last frame's picture) */
#ifdef RAC_LOOK_SCENE
        /* Sky-only reflection: once the noise drops out, the surviving long waves draw regular
           bands. The steep Fresnel edge adds harmonics well above the waves' own frequency.
           Ease out their slope together over the footprint where the noise disappears. */
        m.y *= 1.0 - smoothstep(0.13, 0.55, px);
#endif
        vec4 wa = sm_waves_aa(N, P, m.y, t, px);
        vec3 Nw = wa.xyz;
        if (rain > 0.0) Nw = sm_rain(Nw, P, t, rain * 0.5 * sm_sky(P));
#ifdef RAC_LOOK_WAVES  /* (water that reacts, water_glsl.h: the waves of what moves in it, over the water's own) */
        vec2 wv = wv_slope(P.xy, V, px) * smoothstep(0.3, 0.7, N.z);
        vec3 Nb = Nw;  /* (what lies under is bent by the waves as they are, the light by steeper ones: wv_near) */
        vec2 wn = vec2(0.0);
        if (uWvBox.w > 0.0) {
            wn = wv_near(P.xy, wv);
            Nb = normalize(Nw - vec3(wv, 0.0));
            Nw = normalize(Nw - vec3(wn, 0.0));
            wv_crest(P, wv, normalize(uShSun.xy + vec2(1e-3, 0.0)), max(sm_env(vec3(0.0, 0.0, 1.0), 0.5), L), lit, t, px);
        }
#endif
        vec3 Rw = reflect(-V, Nw);
        float F = 0.02 + 0.98 * pow(1.0 - max(dot(Nw, V), 0.0), 5.0);
        F = mix(0.15, 1.0, F);
        /* (the reflection moved by a gentler slope: the waves as a pixel four times as wide sees them - with the finer trains, the noise
           and the rain, the reflected lights of a city glittered from frame to frame as the camera moved) */
#ifdef RAC_LOOK_WAVES
        vec3 Ng = sm_waves_aa(N, P, m.y, t, px * 4.0 + 0.1).xyz;
        if (uWvBox.w > 0.0) Ng = normalize(Ng - vec3(wn * 0.6, 0.0));
        vec3 refl = sm_water_refl(P, N, Ng, sm_env(Rw, 0.05) * L);
#else
        vec3 refl = sm_water_refl(P, N, sm_waves_aa(N, P, m.y, t, px * 4.0 + 0.1).xyz, sm_env(Rw, 0.05) * L);
#endif
        /* (standing for what lies under it - kV7Fs, a sea blended by its texture's alpha: over that texture's average - where nothing of
           the 3D lies under it in this frame's picture - the void past Pokitaru's skirts of sand around its islands, which seen through
           showed the skirts' edges as hard-edged clear trapezoids -, and far away, where a pixel covers more than half a unit of the
           water: there what lies under it is a thin sliver - the skirts a hair under the surface - drawn or not from frame to frame) */
        sm_w_open = smoothstep(0.35, 0.9, px);
        vec2 uv;
        if (uMat[255].w != 0.0 && sm_under(P, uv) > 1e3) sm_w_open = 1.0;
#ifdef RAC_LOOK_WAVES
        if (uWvLook.x > 0.0 && sm_w_open < 1.0) {
            wv_under = wv_bent(P, V, N, Nb, px);
            wv_under.w *= 1.0 - sm_w_open;
        }
        if (uWvLook.z > 0.0) wv_flat = uWvLook.z * pow(1.0 - max(dot(Nw, V), 0.0), 5.0);
#endif
        if (sm_refl_dbg.x >= 0.0) { sm_w_open = 1.0; return sm_refl_dbg; }  /* (RAC1_REFLECT_DEBUG) */
        return lit * (1.0 - 0.35 * F * m.x) + m.x * (refl * (F * 0.7) + sm_spec(Nw, V, 0.07 + 0.18 * wa.w, vec3(0.02)) * 1.5);
    }
    /* mud: a wetness, b drift; quicksand: a drift, b gloss - a sheen over the slow drift (sh_mat_uv) */
    float g = ty == 6 ? m.x : m.y;
    float Fm = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);
    return lit * (1.0 - 0.25 * g) + g * (sm_spec(N, V, ty == 6 ? 0.38 : 0.5, vec3(0.04)) * 0.8 + sm_env(R, 0.5) * L * (Fm * 0.5));
}
/* a pane of glass: o the texel shaded (its alpha 128 / 255 full, blended over what is behind), s its slot. A reflection of the sky and
   the ground and the sun's glint are added over it, and it lets less through at grazing angles, as glass does; a texel of full or no
   alpha (the frame, a hole) stays. m.x its strength, m.y the glint's roughness */
vec4 sh_glass(vec4 o, uint s) {
#if defined(RAC_LOOK_SCENE) || (defined(SH_MOBY) && defined(SH_PIXEL))
    if (sm_type(s) != 9) return o;
    float a = clamp(o.a * (255.0 / 128.0), 0.0, 1.0), k = uMat[s].x * smoothstep(0.0, 0.1, a) * (1.0 - smoothstep(0.9, 1.0, a));
    if (k <= 0.0) return o;
    vec3 N = sh_n, V = normalize(uShCam - vShWorld), R = reflect(-V, N);
    float F = min(k * (0.06 + 0.94 * pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 4.0)), 1.0), sun = sh_state.w > 0.0 ? sh_state.x : 1.0;
    vec3 above = uSsrSky.rgb * mix(1.45, 0.8, smoothstep(0.0, 0.9, R.z)), below = uSsrSky.rgb * mix(0.14, 0.5, smoothstep(0.05, 0.95, -R.z));
    vec3 refl = mix(below, above, smoothstep(-0.12, 0.12, R.z)) * (F * mix(0.45, 1.0, sun)) + k * sm_spec(N, V, clamp(uMat[s].y, 0.03, 1.0), vec3(0.05));
    vec3 c = o.rgb * a + refl;  /* (what the pane adds to the picture: the reflection whole, not thinned by the alpha) */
    float a2 = clamp(max(a + (1.0 - a) * F, max(c.r, max(c.g, c.b))), 0.0, 1.0);  /* (a strong glint: opaque enough for its colour to stay within 1) */
    return vec4(c / a2, a2 * (128.0 / 255.0));
#else
    return o;
#endif
}
/* the material, then its glow (an emissive line's strength and threshold on the same texture: a lamp's metal body and its bulb);
   lava is emissive by itself */
vec3 sh_material(vec3 lit, vec3 orig, vec3 tex, vec3 light, uint s) {
    int ty = sm_type(s);
    if (ty == 0) return lit;
    vec3 r = sm_material(lit, orig, tex, light, s, ty);
    return ty == 4 || uMat[0].x == 0.0 ? r : sh_glow(r, orig, tex, uEmis[s]);  /* (Surface Detail Off: sh_emissive glowed it already) */
}
)glsl";

}  // namespace rac::look::glsl
#endif  // RAC_LOOK_MATERIAL_GLSL_H
