// rac/look/glsl.h: the shared GLSL of the passes on the finished picture (module look, docs/graphics.md, G1): the ambient
// occlusion's modes (SSAO, SSAO+, HBAO, GTAO, MXAO), its blurs, and the sun's rays. Bodies only: a pass's declarations (its
// samplers, its uniforms or uniform buffer, its outputs) are its backend's, written before the body. From rac1-native's
// src/game/render/mrp_lighting.cpp (OpenGL) and tools/gen_vk_shaders.py (Vulkan), whose bodies were the same.
//
// What a head must give besides its declarations:
//   kAoBlurBody, kAoBlurSepBody   RAC_LOOK_STENCIL_UV, where vUv is in the stencil (OpenGL: vUv)
//   kRaysMaskBody                 RAC_LOOK_SRC_UV, where vUv is in the depth and the colour (OpenGL: vUv); RAC_LOOK_RAYS_NEAR(d) may say
//                                 which depths are not the sky (left out: under 1)
//   kRaysBlurBody                 uTaps (int), a uniform or a macro, and RAC_LOOK_ASPECT, the view's width / height (OpenGL: uAspect)
//   kFxaaBody                     nothing: a function, rac_look_fxaa, over a sampler2D called uColor (or RAC_LOOK_FXAA_TEX)
//   kMxaoPyrBody                  out vec4 FragPyr, after kMxaoCommon; kMxaoBody: out float FragAo, after kMxaoCommon
// tools/look_glsl.py reads the same strings for a game's shader generator (Python).
#ifndef RAC_LOOK_GLSL_H
#define RAC_LOOK_GLSL_H

namespace rac::look::glsl {

inline constexpr const char* kAoBody = R"glsl(
// (the hooks a game's head may define before this, docs/graphics.md G1b; the defaults are rac1's: world space through uInvVP / uVP,
// the depth a projection's 0..1, the sky at 1)
#ifndef RAC_LOOK_SKY
#define RAC_LOOK_SKY(d) ((d) >= 1.0)
#endif
#ifndef RAC_LOOK_NEAR
#define RAC_LOOK_NEAR(d) ((d) < 1.0)
#endif
#ifndef RAC_LOOK_KEY
#define RAC_LOOK_KEY(d) (d)
#endif
#ifndef RAC_LOOK_DTEX
#define RAC_LOOK_DTEX(uv) texture(uDepth, uv).r
#endif
// a point's clip position (its uv: xy / w * 0.5 + 0.5), the depth the point would have there, and whether the depth sd there is
// in front of it
#ifndef RAC_LOOK_CLIP
#define RAC_LOOK_CLIP(P) uVP * vec4(P, 1.0)
#endif
#ifndef RAC_LOOK_CLIP_DEPTH
#define RAC_LOOK_CLIP_DEPTH(c) c.z / c.w * 0.5 + 0.5
#endif
#ifndef RAC_LOOK_IN_FRONT
#define RAC_LOOK_IN_FRONT(sd, zs) sd < zs - 0.00002
#endif
#ifndef RAC_LOOK_EYE
#define RAC_LOOK_EYE uCam
#endif
#ifndef RAC_LOOK_OCC_OUT
#define RAC_LOOK_OCC_OUT(ao) FragAo = (ao)
#endif
#ifndef RAC_LOOK_OWN_WORLD
vec3 world(vec2 uv, float d) {
    vec4 p = uInvVP * vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}
#endif
void main() {
    float d = RAC_LOOK_DTEX(vUv);
    vec3 P = world(vUv, d);
    vec3 dPdx = dFdx(P), dPdy = dFdy(P);  // (before any return: derivatives in non-uniform control flow are undefined)
    if (RAC_LOOK_SKY(d)) { RAC_LOOK_OCC_OUT(1.0); return; }
    int mode = int(uParam.w + 0.5);
    vec3 N;
    if (mode <= 1) {
        N = cross(dPdx, dPdy);
    } else {
#ifdef RAC_LOOK_DSIZE
        vec2 texel = 1.0 / RAC_LOOK_DSIZE;
#else
        vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));
#endif
        float dr = RAC_LOOK_DTEX(vUv + vec2(texel.x, 0.0));
        float dl = RAC_LOOK_DTEX(vUv - vec2(texel.x, 0.0));
        float du = RAC_LOOK_DTEX(vUv + vec2(0.0, texel.y));
        float dd = RAC_LOOK_DTEX(vUv - vec2(0.0, texel.y));
        vec3 dPx = (abs(RAC_LOOK_KEY(dr) - RAC_LOOK_KEY(d)) < abs(RAC_LOOK_KEY(d) - RAC_LOOK_KEY(dl)) && RAC_LOOK_NEAR(dr))
                       ? (world(vUv + vec2(texel.x, 0.0), dr) - P)
                       : (RAC_LOOK_NEAR(dl) ? (P - world(vUv - vec2(texel.x, 0.0), dl)) : dPdx);
        vec3 dPy = (abs(RAC_LOOK_KEY(du) - RAC_LOOK_KEY(d)) < abs(RAC_LOOK_KEY(d) - RAC_LOOK_KEY(dd)) && RAC_LOOK_NEAR(du))
                       ? (world(vUv + vec2(0.0, texel.y), du) - P)
                       : (RAC_LOOK_NEAR(dd) ? (P - world(vUv - vec2(0.0, texel.y), dd)) : dPdy);
        N = cross(dPx, dPy);
    }
    if (dot(N, N) < 1e-12) { RAC_LOOK_OCC_OUT(1.0); return; }
    N = normalize(N);
    vec3 V = RAC_LOOK_EYE - P;
    float vlen = length(V);
    V /= max(vlen, 1e-5);
    if (dot(N, V) < 0.0) N = -N;
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float noise2 = fract(52.9829189 * fract(dot(gl_FragCoord.xy + vec2(17.0, 31.0), vec2(0.06711056, 0.00583715))));
    vec3 t = normalize(abs(N.z) < 0.9 ? cross(N, vec3(0.0, 0.0, 1.0)) : cross(N, vec3(1.0, 0.0, 0.0)));
    vec3 b = cross(N, t);
    float R = uParam.x;
    {  // (the reach capped on the screen: a surface near the camera looks no further than 4 % of the view's height - the taps
       // far apart on the screen were most of the cost, for an occlusion that hardly changes)
        vec4 c0 = RAC_LOOK_CLIP(P), c1 = RAC_LOOK_CLIP(P + b * R);
        if (c0.w > 0.0 && c1.w > 0.0) {
            float px = length(c1.xy / c1.w - c0.xy / c0.w) * 0.5;
            if (px > 0.04) R *= 0.04 / px;
        }
    }
    float invR2 = 1.0 / max(R * R, 1e-4);

    if (mode <= 2) {
        float a = 6.2831853 * noise;
        vec3 T = t * cos(a) + b * sin(a), B = cross(N, T);
        float occ = 0.0;
        const int K = 12;
        for (int i = 0; i < K; ++i) {
            float fi = (float(i) + 0.5) / float(K);
            float z = sqrt(1.0 - fi);
            float r = sqrt(fi), ph = float(i) * 2.3999632;
            vec3 h = T * (r * cos(ph)) + B * (r * sin(ph)) + N * z;
            float s = mix(0.15, 1.0, fi * fi) * R;
            vec3 S = P + N * uParam.z + h * s;
            vec4 c = RAC_LOOK_CLIP(S);
            if (c.w <= 0.0) continue;
            vec2 suv = c.xy / c.w * 0.5 + 0.5;
            if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
            float sd = RAC_LOOK_DTEX(suv);
            float zs = RAC_LOOK_CLIP_DEPTH(c);
            if (RAC_LOOK_IN_FRONT(sd, zs)) {
                float dist = length(world(suv, sd) - S);
                occ += smoothstep(0.0, 1.0, R * 1.5 / max(dist, 1e-3) - 0.5);
            }
        }
        RAC_LOOK_OCC_OUT(1.0 - uParam.y * occ / float(K));
        return;
    }

    if (mode == 3) {
        // HBAO: 4 directions x 3 steps (12 taps), horizon angle sin(h) with quadratic distance attenuation
        const int D = 4, S = 3;
        float occ = 0.0;
        for (int d_i = 0; d_i < D; ++d_i) {
            float phi = (float(d_i) + noise) * (6.2831853 / float(D));
            vec3 dir = t * cos(phi) + b * sin(phi);
            float max_sin_h = 0.12;
            float best_att = 0.0;
            for (int s_i = 1; s_i <= S; ++s_i) {
                float frac_r = (float(s_i) - 0.5 + 0.5 * noise2) / float(S);
                vec3 Q = P + N * uParam.z + dir * (frac_r * R);
                vec4 c = RAC_LOOK_CLIP(Q);
                if (c.w <= 0.0) continue;
                vec2 suv = c.xy / c.w * 0.5 + 0.5;
                if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
                float sd = RAC_LOOK_DTEX(suv);
                if (RAC_LOOK_SKY(sd)) continue;
                vec3 H = world(suv, sd) - P;
                float d2 = dot(H, H);
                if (d2 < 1e-5 || d2 > R * R * 1.44) continue;
                float sin_h = dot(H, N) * inversesqrt(d2);
                if (sin_h > max_sin_h) {
                    float att = clamp(1.0 - d2 * invR2, 0.0, 1.0);
                    best_att += (sin_h - max_sin_h) * att;
                    max_sin_h = sin_h;
                }
            }
            occ += clamp(best_att, 0.0, 1.0);
        }
        RAC_LOOK_OCC_OUT(clamp(1.0 - uParam.y * 1.25 * (occ / float(D)), 0.0, 1.0));
        return;
    }

    // GTAO (mode 4 & 5): 3 slice directions x 2 sides x 3 steps (18 taps), cosine-weighted horizon integral
    const int D = 3, S = 3;
    float vis = 0.0;
    for (int d_i = 0; d_i < D; ++d_i) {
        float phi = (float(d_i) + noise) * (3.14159265 / float(D));
        vec3 dir = t * cos(phi) + b * sin(phi);
        float h1 = -1.0, h2 = -1.0;
        for (int s_i = 1; s_i <= S; ++s_i) {
            float step_r = ((float(s_i) - 0.5 + 0.5 * noise2) / float(S)) * R;
            vec4 cp = RAC_LOOK_CLIP(P + N * uParam.z + dir * step_r);
            if (cp.w > 0.0) {
                vec2 uvp = cp.xy / cp.w * 0.5 + 0.5;
                if (all(greaterThanEqual(uvp, vec2(0.0))) && all(lessThanEqual(uvp, vec2(1.0)))) {
                    float sdp = RAC_LOOK_DTEX(uvp);
                    if (RAC_LOOK_NEAR(sdp)) {
                        vec3 Hp = world(uvp, sdp) - P;
                        float d2 = dot(Hp, Hp);
                        if (d2 > 1e-5) {
                            float c_h = dot(Hp, N) * inversesqrt(d2);
                            float falloff = clamp(1.0 - d2 * invR2, 0.0, 1.0);
                            h1 = max(h1, mix(-1.0, c_h, falloff));
                        }
                    }
                }
            }
            vec4 cn = RAC_LOOK_CLIP(P + N * uParam.z - dir * step_r);
            if (cn.w > 0.0) {
                vec2 uvn = cn.xy / cn.w * 0.5 + 0.5;
                if (all(greaterThanEqual(uvn, vec2(0.0))) && all(lessThanEqual(uvn, vec2(1.0)))) {
                    float sdn = RAC_LOOK_DTEX(uvn);
                    if (RAC_LOOK_NEAR(sdn)) {
                        vec3 Hn = world(uvn, sdn) - P;
                        float d2 = dot(Hn, Hn);
                        if (d2 > 1e-5) {
                            float c_h = dot(Hn, N) * inversesqrt(d2);
                            float falloff = clamp(1.0 - d2 * invR2, 0.0, 1.0);
                            h2 = max(h2, mix(-1.0, c_h, falloff));
                        }
                    }
                }
            }
        }
        // (h: the sine of each side's horizon's elevation over the surface's plane; the cosine-weighted share of a side's quarter
        // circle above its horizon is 1 - sin(elevation): a free side 1, a wall up to the normal 0)
        float slice_vis = 0.5 * ((1.0 - max(h1, 0.0)) + (1.0 - max(h2, 0.0)));
        vis += clamp(slice_vis, 0.0, 1.0);
    }
    vis /= float(D);
    // Multi-bounce approximation (Jimenez et al. 2016)
    float mb = vis / (vis * 0.6 + 0.4);
    RAC_LOOK_OCC_OUT(clamp(mix(1.0, mix(vis, mb, 0.35), uParam.y * 1.15), 0.0, 1.0));
}
)glsl";

inline constexpr const char* kAoBlurBody = R"glsl(
void main() {
    float d0 = texture(uDepth, vUv).r;
    if (d0 >= 1.0) discard;
    float sum = 0.0, w = 0.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            vec2 uv = vUv + vec2(x, y) * uTexel;
            float d = texture(uDepth, uv).r;
            float k = abs(d - d0) < 0.0005 ? 1.0 : 0.0;
            sum += texture(uAo, uv).r * k;
            w += k;
        }
    float ao = w > 0.0 ? sum / w : 1.0;
    float k = 1.0;
    if (uMoby < 1.0 && (texture(uStencil, RAC_LOOK_STENCIL_UV).r & 1u) != 0u) k = uMoby;
    FragColor = vec4(vec3(mix(1.0, ao, k)), 1.0);
}
)glsl";

inline constexpr const char* kAoBlurSepBody = R"glsl(
void main() {
    float d0 = texture(uDepth, vUv).r;
    if (d0 >= 1.0) { FragColor = vec4(1.0); return; }
    const float gw[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    float sum = texture(uAo, vUv).r * gw[0], w = gw[0];
    for (int i = 1; i <= 4; ++i) {
        vec2 off = uTexel * float(i);
        vec2 uv1 = vUv + off, uv2 = vUv - off;
        float d1 = texture(uDepth, uv1).r, d2 = texture(uDepth, uv2).r;
        float k1 = gw[i] * exp(-abs(d1 - d0) * 3500.0);
        float k2 = gw[i] * exp(-abs(d2 - d0) * 3500.0);
        sum += texture(uAo, uv1).r * k1 + texture(uAo, uv2).r * k2;
        w += k1 + k2;
    }
    float ao = w > 1e-5 ? sum / w : 1.0;
    float k = 1.0;
    if (uMoby < 1.0 && (texture(uStencil, RAC_LOOK_STENCIL_UV).r & 1u) != 0u) k = uMoby;
    FragColor = vec4(vec3(mix(1.0, ao, k)), 1.0);
}
)glsl";

inline constexpr const char* kMxaoCommon = R"glsl(
// (the hooks a game's head may define before this, docs/graphics.md G1b; the defaults are rac1's: its depth a projection's 0..1,
// the sky at 1, the rays from the inverted view-projection)
#ifndef RAC_LOOK_SKY
#define RAC_LOOK_SKY(d) ((d) >= 1.0)
#endif
#ifndef RAC_LOOK_NEAR
#define RAC_LOOK_NEAR(d) ((d) < 1.0)
#endif
#ifndef RAC_LOOK_KEY
#define RAC_LOOK_KEY(d) (d)
#endif
// the depth's taps (a game whose view sits in a bigger image maps uv to it here)
#ifndef RAC_LOOK_DTEX
#define RAC_LOOK_DTEX(uv) texture(uDepth, uv).r
#endif
#ifndef RAC_LOOK_DGATHER
#define RAC_LOOK_DGATHER(uv) textureGather(uDepth, uv)
#endif
#ifndef RAC_LOOK_OWN_RAYS
// the camera's rays: the ray through a point of the view affine on the screen, scaled so that the view's centre has length 1 - a
// point is the eye + ray * t, t its depth along the view's axis in those units (mxao_rays: from the inverted view-projection)
vec3 ray(vec2 uv) { return uR0.xyz + uv.x * uRx.xyz + uv.y * uRy.xyz; }
// t from the depth: its inverse is affine in the depth (a perspective), taken from the far plane's (no cancellation near it)
float ray_t(float d) { return 1.0 / max(uLin.y + uLin.x * (d - 1.0), 1e-7); }
#endif
// the depth's view in texels (Vulkan: its place in a bigger image, uDMap), its texel, and its texels per pixel of level 0
vec2 g_dsz, g_dtx, g_dpp;
void depth_init() {
#ifdef RAC_LOOK_DSIZE
    g_dsz = RAC_LOOK_DSIZE;
#else
    g_dsz = vec2(textureSize(uDepth, 0));
#endif
    g_dtx = 1.0 / g_dsz;
    g_dpp = g_dsz / uLin.zw;
}
// level 0's pixel p: the depth's texel under its centre (at half resolution the pixel's centre is a corner of four: the first of
// them, as the rasterizer's interpolated coordinate mostly gave the earlier passes) - its depth,
// its four neighbours' (two gathers: the texel and the ones after it, the ones before it and the texel), its uv and its point P
// from the eye
struct L0 { vec2 uv; float d, dr, dl, du, dd; vec3 P; };
L0 l0_read(vec2 p) {
    L0 s;
    vec2 c = floor((p + 0.5) * g_dpp - 0.25);
    vec4 g1 = RAC_LOOK_DGATHER((c + 1.0) * g_dtx), g0 = RAC_LOOK_DGATHER(c * g_dtx);
    s.d = g1.w;
    s.dr = g1.z;
    s.du = g1.x;
    s.dl = g0.x;
    s.dd = g0.z;
    s.uv = (c + 0.5) * g_dtx;
    s.P = ray(s.uv) * ray_t(s.d);
    return s;
}
// (level 0 as RGBA16F kept it: the averages and the occlusion see the same values as from a texture)
vec4 q16(vec4 v) { return vec4(unpackHalf2x16(packHalf2x16(v.xy)), unpackHalf2x16(packHalf2x16(v.zw))); }
float q16(float x) { return unpackHalf2x16(packHalf2x16(vec2(x, 0.0))).x; }
// level 0's normal and distance: the face's normal from the depth, per axis the neighbour with the smaller depth step (as SSAO+: no
// false ridges at silhouettes; fdx / fdy the step to the pixel beside when both neighbours are sky), toward the camera. The sky and
// a degenerate face: no normal, far away
vec4 face(L0 s, vec3 fdx, vec3 fdy) {
    if (RAC_LOOK_SKY(s.d)) return vec4(0.0, 0.0, 0.0, 60000.0);
    vec2 tx = g_dtx, uv = s.uv;
    float d = s.d;
    // (per axis the side taken first, then its one point: the step toward it, turned to point along the axis)
    bool r = abs(RAC_LOOK_KEY(s.dr) - RAC_LOOK_KEY(d)) < abs(RAC_LOOK_KEY(d) - RAC_LOOK_KEY(s.dl)) && RAC_LOOK_NEAR(s.dr),
         u = abs(RAC_LOOK_KEY(s.du) - RAC_LOOK_KEY(d)) < abs(RAC_LOOK_KEY(d) - RAC_LOOK_KEY(s.dd)) && RAC_LOOK_NEAR(s.du);
    float sx = r ? 1.0 : -1.0, sy = u ? 1.0 : -1.0, nx = r ? s.dr : s.dl, ny = u ? s.du : s.dd;
    vec3 dPx = RAC_LOOK_NEAR(nx) ? (ray(uv + vec2(sx * tx.x, 0.0)) * ray_t(nx) - s.P) * sx : fdx;
    vec3 dPy = RAC_LOOK_NEAR(ny) ? (ray(uv + vec2(0.0, sy * tx.y)) * ray_t(ny) - s.P) * sy : fdy;
    vec3 N = cross(dPx, dPy);
    if (dot(N, N) < 1e-12) return vec4(0.0, 0.0, 0.0, 60000.0);
    N = normalize(N);
    if (dot(N, ray(uv)) > 0.0) N = -N;  // (toward the camera)
    return vec4(N, ray_t(d));
}
)glsl";

inline constexpr const char* kMxaoPyrBody = R"glsl(
void main() {
    depth_init();
    vec2 p = floor(vUv * floor(uLin.zw * 0.5)) * 2.0;  // (level 0's first pixel of the four)
    L0 s[4];
    for (int i = 0; i < 4; ++i) s[i] = l0_read(p + vec2(i & 1, i >> 1));
    // (the steps to the pixel beside, as a fragment's derivatives within its 2 x 2: the four are one)
    vec3 fdx0 = s[1].P - s[0].P, fdx1 = s[3].P - s[2].P, fdy0 = s[2].P - s[0].P, fdy1 = s[3].P - s[1].P;
    FragPyr = (q16(face(s[0], fdx0, fdy0)) + q16(face(s[1], fdx0, fdy1)) + q16(face(s[2], fdx1, fdy0)) + q16(face(s[3], fdx1, fdy1))) * 0.25;
}
)glsl";

inline constexpr const char* kMxaoBody = R"glsl(
#ifndef RAC_LOOK_PYR_LAST
#define RAC_LOOK_PYR_LAST (uParam2.y)
#endif
#ifndef RAC_LOOK_AO_OUT
#define RAC_LOOK_AO_OUT(ao, dist) FragAo = (ao)
#endif
// level 0's distance from a depth (as its texture held it), and bilinear at uv (as a texture's tap): at full resolution the four
// depths one gather, at half resolution four texels apart
float l0_dist(float d) { return RAC_LOOK_SKY(d) ? 60000.0 : q16(ray_t(d)); }
float l0_dist_at(vec2 uv) {
    vec2 f = uv * uLin.zw - 0.5, i0 = floor(f), fr = f - i0;
    vec4 g;
    if (g_dpp.x == 1.0 && g_dpp.y == 1.0) {
        g = RAC_LOOK_DGATHER((i0 + 1.0) * g_dtx);
    } else {
        vec2 hi = uLin.zw - 1.0, a = clamp(i0, vec2(0.0), hi), b = clamp(i0 + 1.0, vec2(0.0), hi);
        a = (floor((a + 0.5) * g_dpp - 0.25) + 0.5) * g_dtx;
        b = (floor((b + 0.5) * g_dpp - 0.25) + 0.5) * g_dtx;
        g = vec4(RAC_LOOK_DTEX(vec2(a.x, b.y)), RAC_LOOK_DTEX(b), RAC_LOOK_DTEX(vec2(b.x, a.y)), RAC_LOOK_DTEX(a));
    }
    return mix(mix(l0_dist(g.w), l0_dist(g.z), fr.x), mix(l0_dist(g.x), l0_dist(g.y), fr.x), fr.y);
}
#define uBias (uParam.z)
void main() {
    depth_init();
    // this pixel's level 0: the face's normal and its distance
    L0 s0 = l0_read(floor(vUv * uLin.zw));
    vec3 fdx = dFdx(s0.P), fdy = dFdy(s0.P);  // (before any return: derivatives in non-uniform control flow are undefined)
    vec4 c0 = q16(face(s0, fdx, fdy));
    float dist = c0.a;
    if (dist > 50000.0 || dot(c0.rgb, c0.rgb) < 0.25) { RAC_LOOK_AO_OUT(1.0, dist); return; }
    vec3 Nf = normalize(c0.rgb);  // (the face's own normal)
    vec3 dir0 = ray(vUv);
    vec3 P = dir0 * dist;  // (from the eye)
    dir0 = normalize(dir0);
    float R = uParam.x * mix(1.0, 2.0, clamp(dist / 120.0, 0.0, 1.0));  // (the reach in world units, wider far away)
    vec2 tx = uParam2.zw;  // (one texel of level 0)

    // the reach on the screen, in pixels of level 0 (capped: 12 % of the view's height)
#ifdef RAC_LOOK_REACH_PX
    float rpx = RAC_LOOK_REACH_PX(P, dir0, R, dist, tx);
#else
    vec3 side = normalize(cross(dir0, abs(dir0.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
    vec3 Pw = uEye.xyz + P;
    vec4 a0 = uVP * vec4(Pw, 1.0), a1 = a0 + uVP * vec4(side * R, 0.0);
    float rpx = a1.w > 0.0 ? length((a1.xy / a1.w - a0.xy / a0.w) * 0.5 / tx) : 0.0;
#endif
    rpx = min(rpx, 0.12 / tx.y);
    if (rpx < 1.5) { RAC_LOOK_AO_OUT(1.0, dist); return; }
    // The smooth normal: the face's normal averaged with the pyramid's coarser levels around the point (4 diagonal taps at a
    // quarter of the reach on the screen, 4 straight ones at half of it, each from a level whose texel is about half that distance:
    // a wider footprint up close, where a low-poly surface's facets are large), each weighted by how well it continues this
    // surface - its normal within about 60 degrees of the face's, its point near the face's plane and within the reach - so a
    // low-poly shrub's or terrain's facets blend into one curved surface while a box's corner or an object in front stays apart.
    float s1 = clamp(rpx * 0.25, 4.0, 64.0);
    float lod1 = clamp(floor(log2(s1)) - 1.0, 1.0, max(RAC_LOOK_PYR_LAST - 1.0, 1.0));  // (level 1 at least: s1 is 4 pixels or more)
    vec3 Ns = Nf;
    float R2 = R * R;
    for (int i = 0; i < 8; ++i) {
        float lod = i < 4 ? lod1 : lod1 + 1.0;
        float o1 = i < 4 ? s1 * 0.7071 : s1 * 2.0;
        vec2 o = i < 4 ? vec2((i & 1) != 0 ? o1 : -o1, (i & 2) != 0 ? o1 : -o1)
                       : vec2(i == 4 ? o1 : i == 5 ? -o1 : 0.0, i == 6 ? o1 : i == 7 ? -o1 : 0.0);
        vec2 uv = vUv + o * tx;
        // (the weight times the average's length, as the normal's: its share where the level mixed sky or other faces in; the
        // lengths' square roots and divisions folded away)
        vec4 s = textureLod(uPyr, uv, lod - 1.0);  // (uPyr's level 0 is level 1)
        float ls2 = dot(s.rgb, s.rgb);
        if (ls2 < 0.09 || s.a > 50000.0) continue;
        vec3 v = ray(uv) * s.a - P;
        float lv2 = dot(v, v);
        float off_plane = abs(dot(v, Nf)) * inversesqrt(max(lv2, 1e-8));
        float w = smoothstep(0.45, 0.85, dot(s.rgb, Nf) * inversesqrt(ls2)) * (1.0 - smoothstep(0.35, 0.6, off_plane)) * step(lv2, R2);
        Ns += s.rgb * w;
    }
    Ns = normalize(Ns);

    // more taps for a reach that covers more of the view (near), fewer far: 4 to 12 (by its share of the view's height, so a higher
    // resolution does not take more taps)
    int K = clamp(int(rpx * tx.y * 135.0), 4, 12);
    float rot = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float inv_r2 = 1.0 / (R * R);
    // a surface seen edge-on (a far ceiling or floor) carries the depth buffer's steps, which would read as rows of small ridges: a
    // higher bias there
    float bias = mix(uBias, 0.65, smoothstep(0.3, 0.05, abs(dot(Ns, dir0))));
    float occ = 0.0, wsum = 0.0, ib = 1.0 / (1.0 - bias);
    for (int i = 0; i < 12; ++i) {
        if (i >= K) break;
        // a Vogel disc: the i-th tap at the golden angle from the last, its distance the square root of its share (even over the
        // disc's area), the whole disc turned per pixel
        float r = sqrt((float(i) + 0.5) / float(K)) * rpx;
        float a = float(i) * 2.3999632 + rot;
        vec2 uv = vUv + vec2(cos(a), sin(a)) * r * tx;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) continue;
        // the pyramid's level by the tap's distance on the screen: one level per doubling past 4 pixels (far taps read averages),
        // the nearest level as a texture's nearest mip would take it (level 0 from the depth)
        float lod = clamp(log2(r) - 2.0, 0.0, RAC_LOOK_PYR_LAST);
        float sd = lod <= 0.5 ? l0_dist_at(uv) : textureLod(uPyr, uv, ceil(lod + 0.5) - 2.0).a;
        wsum += 1.0;
        if (sd > 50000.0) continue;
        vec3 v = ray(uv) * sd - P;
        float l2 = dot(v, v);
        float il = inversesqrt(max(l2, 1e-6));
        // occluded by the cosine of the tap's direction to the smooth normal past a bias (the smooth surface's own gentle bends,
        // its facets and its depth noise occlude nothing), fading out to the reach
        occ += clamp((dot(v, Ns) * il - bias) * ib, 0.0, 1.0) * clamp(1.0 - l2 * inv_r2, 0.0, 1.0);
    }
    float vis = clamp(1.0 - uParam.y * occ / max(wsum, 1.0), 0.0, 1.0);
    // the optional bounce: the light the surroundings send back (a grey approximation, as GTAO's), off unless RAC1_AO_BOUNCE
    vis = mix(vis, vis / (vis * 0.6 + 0.4), uParam2.x);
    RAC_LOOK_AO_OUT(vis, dist);
}
)glsl";

inline constexpr const char* kRaysMaskBody = R"glsl(
#ifndef RAC_LOOK_RAYS_NEAR
#define RAC_LOOK_RAYS_NEAR(d) ((d) < 1.0)  // (a depth that is not the sky)
#endif
void main() {
    vec2 suv = RAC_LOOK_SRC_UV;  // (where the view is in the depth and the colour: the whole of them in OpenGL)
    float d = texture(uDepth, suv).r;
    if (RAC_LOOK_RAYS_NEAR(d)) { FragColor = vec4(0.0); return; }
    vec3 c = texture(uColor, suv).rgb;
    vec2 v = (vUv - uSun) * uAspect;
    float k = exp(-dot(v, v) * 6.0);  // (the sky near the sun)
    float lum = dot(c, vec3(0.299, 0.587, 0.114));
    FragColor = vec4(mix(c, uTint * lum, 0.5) * k, 1.0);
}
)glsl";

inline constexpr const char* kRaysBlurBody = R"glsl(
void main() {
    int N = uTaps;
    float uAspect = RAC_LOOK_ASPECT;  // (the view's width / height: OpenGL's uniform of that name, or where the backend keeps it)
    vec2 delta = (vUv - uSun) * (uParam.x / float(N));
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec2 uv = vUv - delta * noise;  // (dithered start: no rings)
    vec3 sum = vec3(0.0);
    float decay = 1.0;
    for (int i = 0; i < N; ++i) {
        uv -= delta;
        sum += texture(uMask, uv).rgb * decay * uParam.z;
        decay *= uParam.y;
    }
    // how open the sky around the sun is, 0..1: the mask's sky on a 6 x 6 grid around the sun's place (the view's heights), weighted
    // as the mask weights the sky; in the texel (0, 0) alone, where the add reads it
    float os = 0.0, ow = 1e-6;
    if (gl_FragCoord.x < 1.0 && gl_FragCoord.y < 1.0) {
        for (int j = 0; j < 6; ++j) {
            for (int i = 0; i < 6; ++i) {
                vec2 o = (vec2(float(i), float(j)) - 2.5) * 0.12;
                vec2 q = clamp(uSun + vec2(o.x / uAspect, o.y), 0.0, 1.0);  // (a sun off the view: the sky at the view's edge)
                float w = exp(-dot(o, o) * 6.0);
                os += texture(uMask, q).a * w;
                ow += w;
            }
        }
    }
    FragColor = vec4(sum * uParam.w, os / ow);
}
)glsl";

inline constexpr const char* kRaysSplitBody = R"glsl(
void main() {
    // the rays here and across them (to the sides, square to the way toward the sun): what they share is the broad light of the
    // sky, what this texel has above it a shaft
    vec2 asp = vec2(uB.x, 1.0);
    vec2 v = (vUv - uA.xy) * asp;
    vec2 side = normalize(vec2(-v.y, v.x) + vec2(1e-6, 0.0)) / asp;
    vec3 r = texture(uRays, vUv).rgb;
    vec3 across = 0.25 * (texture(uRays, vUv + side * 0.05).rgb + texture(uRays, vUv - side * 0.05).rgb +
                          texture(uRays, vUv + side * 0.11).rgb + texture(uRays, vUv - side * 0.11).rgb);
    vec3 broad = min(r, across), shaft = r - broad;
    // an open sky around the sun (the blur's texel (0, 0)'s alpha toward 1): its broad light is a glare, kept mostly near the sun; in
    // a covered view (toward 0: a tunnel's mouth, the gaps in a roof of leaves) all of it stays
    float glare = uB.y * mix(uB.z, 1.0, exp(-dot(v, v) * uB.w));
    float open = smoothstep(0.2, 0.6, texelFetch(uRays, ivec2(0), 0).a);
    FragColor = vec4(shaft + broad * mix(1.0, glare, open), 1.0);
}
)glsl";

inline constexpr const char* kRaysAddBody = R"glsl(
void main() { FragColor = vec4(uCap * (1.0 - exp(-texture(uRays, vUv).rgb * uK / uCap)), 0.0); }  // (blended as a screen)
)glsl";

// FXAA (Timothy Lottes' FXAA, the compact form), from rac2-native-game's src/render/vk/shaders/picture.frag, its maths unchanged:
// the edges found on the picture's own pixel grid and smoothed along their direction. rac_look_fxaa(uv, 1 / the picture's size)
// is the pixel's colour. The picture is sampled with a linear filter, clamped at its edges. A head may define RAC_LOOK_FXAA_TEX(uv)
// (a picture that is a part of its image: the uv mapped and clamped inside it)
inline constexpr const char* kFxaaBody = R"glsl(
#ifndef RAC_LOOK_FXAA_TEX
#define RAC_LOOK_FXAA_TEX(uv) texture(uColor, uv).rgb
#endif
vec3 rac_look_fxaa(vec2 p, vec2 texel) {
    const vec3 kLuma = vec3(0.299, 0.587, 0.114);
    const float kSpanMax = 8.0, kReduceMul = 1.0 / 8.0, kReduceMin = 1.0 / 128.0;
    vec3 nw = RAC_LOOK_FXAA_TEX(p + vec2(-1.0, -1.0) * texel);
    vec3 ne = RAC_LOOK_FXAA_TEX(p + vec2(1.0, -1.0) * texel);
    vec3 sw = RAC_LOOK_FXAA_TEX(p + vec2(-1.0, 1.0) * texel);
    vec3 se = RAC_LOOK_FXAA_TEX(p + vec2(1.0, 1.0) * texel);
    vec3 m = RAC_LOOK_FXAA_TEX(p);
    float l_nw = dot(nw, kLuma), l_ne = dot(ne, kLuma), l_sw = dot(sw, kLuma), l_se = dot(se, kLuma), l_m = dot(m, kLuma);
    float l_min = min(l_m, min(min(l_nw, l_ne), min(l_sw, l_se)));
    float l_max = max(l_m, max(max(l_nw, l_ne), max(l_sw, l_se)));
    vec2 dir = vec2(-((l_nw + l_ne) - (l_sw + l_se)), (l_nw + l_sw) - (l_ne + l_se));
    float reduce = max((l_nw + l_ne + l_sw + l_se) * (0.25 * kReduceMul), kReduceMin);
    float rcp_min = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcp_min, vec2(-kSpanMax), vec2(kSpanMax)) * texel;
    vec3 a = 0.5 * (RAC_LOOK_FXAA_TEX(p + dir * (1.0 / 3.0 - 0.5)) + RAC_LOOK_FXAA_TEX(p + dir * (2.0 / 3.0 - 0.5)));
    vec3 b = a * 0.5 + 0.25 * (RAC_LOOK_FXAA_TEX(p + dir * -0.5) + RAC_LOOK_FXAA_TEX(p + dir * 0.5));
    float l_b = dot(b, kLuma);
    return (l_b < l_min || l_b > l_max) ? a : b;
}
)glsl";

}  // namespace rac::look::glsl

#endif
