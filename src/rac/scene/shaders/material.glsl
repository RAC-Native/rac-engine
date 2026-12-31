// What a texture is made of (rac/facade/scene.h's Glow): its highlights and what it mirrors of the sky, after light.glsl and points.glsl
struct Glow {
    vec2 shine;  // strength, from which brightness
    uint material;
    float a, b, c;
};

vec3 fresnel(vec3 f0, float facing) { return f0 + (1.0 - f0) * pow(1.0 - facing, 5.0); }
// The sun's highlight, as far as it is seen, and the point lights', those a texture's colour has already among them
vec3 highlights(vec3 from_eye, vec3 n, vec3 to_eye, float seen, float rough, vec3 f0) {
    float r = clamp(rough, 0.03, 1.0);
    float power = clamp(2.0 / (r * r * r * r) - 2.0, 1.0, 4096.0), norm = (power + 8.0) / 25.1327;
    vec3 sum = vec3(0.0);
    if (light.sun.w > 0.0) {
        vec3 h = normalize(light.sun.xyz + to_eye);
        sum = light.key_colour.rgb * (light.sun.w * seen * norm * pow(max(dot(n, h), 0.0), power) * max(dot(n, light.sun.xyz), 0.0)) * fresnel(f0, max(dot(to_eye, h), 0.0));
    }
    if (light.texel.w == 0.0) return sum;
    uvec4 left = points_near(from_eye);
    vec3 at = light.eye.xyz + from_eye;
    for (int w = 0; w < 4; ++w) {
        uint bits = left[w];
        while (bits != 0u) {
            PointLight p = points[32 * w + findLSB(bits)];
            bits &= bits - 1u;
            vec3 to = p.at.xyz - at;
            float d2 = dot(to, to);
            if (d2 >= p.at.w * p.at.w || d2 <= 0.0) continue;
            float d = sqrt(d2);
            to /= d;
            float facing = dot(n, to);
            if (facing <= 0.0) continue;
            float much = (1.0 - d / p.at.w) * point_aim(p, to);
            vec3 h = normalize(to + to_eye);
            // (half of the light, and of a colour whose 1 is 0x80)
            sum += p.colour.rgb * (0.5 * 128.0 / 255.0 * much * much * norm * pow(max(dot(n, h), 0.0), power) * facing) * fresnel(f0, max(dot(to_eye, h), 0.0));
        }
    }
    return sum;
}

// One layer as a single rac/look slot. Slot 0 and 255 are the clock and options.
// The scene owns the tiled point list and shadow maps, so keep its highlight function.
#define RAC_LOOK_SCENE
#define RAC_LOOK_NO_SKY
#define RAC_LOOK_NO_PICTURE
#define uShOn 1
#define uShPass 0
vec3 scene_eye() { return light.eye.xyz; }
vec4 scene_sun() { return light.sun; }
vec4 scene_key() { return light.key_colour; }
vec4 scene_sky() { return light.sky; }
#define uShCam scene_eye()
#define uShSun scene_sun().xyz
#define uShSunK scene_sun().w
#define uShKey scene_key()
#define uSsrSky scene_sky()
vec4 uMat[256], uMat2[256], uEmis[2], sh_state;
vec3 sh_n, vShWorld;
vec3 sm_spec(vec3 n, vec3 v, float rough, vec3 f0) {
    return highlights(vShWorld - uShCam, n, v, sh_state.y, rough, f0);
}
vec3 sh_glow(vec3 c, vec3 own, vec3 t, vec4 g) {
    if (g.x <= 0.0) return c;
    float much = g.y > 0.0 ? smoothstep(g.y - 0.04, g.y + 0.04, max(t.r, max(t.g, t.b))) : 1.0;
    return mix(c, max(c, own * g.x), much);
}
#include "rac_look/kMatCommon.glsl"
#include "rac_look/kMatSky.glsl"
#include "rac_look/kMatLight.glsl"
#include "rac_look/kMatPicture.glsl"
#include "rac_look/kMatWaterSky.glsl"
#include "rac_look/kMatShimmer.glsl"
#include "rac_look/kMatRelief.glsl"
#include "rac_look/kMatGrass.glsl"
#include "rac_look/kMatSurface.glsl"

void scene_material(Glow g, vec3 relative) {
    // scene::Material -> look::MatType
    const int types[10] = int[10](0, 1, 2, 4, 6, 3, 5, 7, 8, 9);
    vShWorld = light.eye.xyz + relative;
    uEmis[1] = vec4(g.shine, float(types[g.material]), 0.0);
    uMat[0] = vec4(1, light.sky.w, 0, 0);
    uMat[1] = vec4(g.a, g.b, g.c, 0);
    uMat[255] = vec4(0, 0, 1, 0);
    uMat2[0] = vec4(0);
    uMat2[255] = vec4(0.35, 0.15, 60, 0);
}
vec4 scene_shade(vec4 c, vec3 own, vec3 t, vec3 irradiance, vec3 n, float visibility) {
    if (n != vec3(0) && sm_type(1u) != 0) {
        sh_n = n;
        sh_state = vec4(1.0 - (1.0 - visibility) * light.key_colour.w * light.sun.w, visibility, 0, 1);
        c.rgb = sm_material(c.rgb, own, t, irradiance, 1u, sm_type(1u));
        if (sm_type(1u) == 9) {
            c.a *= 128.0 / 255.0;
            c = sh_glass(c, 1u);
            c.a *= 255.0 / 128.0;
        }
    }
#ifdef RAC_LOOK_PREVIEW
    // A negative threshold is reserved for the editor and cannot come from a file.
    if (uEmis[1].y < 0.0) return vec4(mix(c.rgb, vec3(1,0,1), 0.5 + 0.24 * sin(light.sky.w * 6.0)), c.a);
#endif
    c.rgb = sh_glow(c.rgb, own, t, uEmis[1]);
    return c;
}
