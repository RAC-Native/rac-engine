// What a texture is made of (rac/facade/scene.h's Glow): its highlights and what it mirrors of the sky, after light.glsl and points.glsl
const uint kMetal = 1u, kWet = 2u, kLava = 3u, kMud = 4u;
struct Glow {
    vec2 shine;  // strength, from which brightness
    uint material;
    float a, b, c;
};

float cell_value(vec2 p) {  // 0 .. 1, the same on every GPU: whole numbers only
    uvec2 c = uvec2(ivec2(floor(p * 16.0)));
    uint h = c.x * 0x8da6b343u ^ c.y * 0xd8163841u;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return float(h >> 8) * (1.0 / 16777216.0);
}
vec3 noise(vec2 p) {  // a value between the cells', and its slope
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);
    float a = cell_value(i), b = cell_value(i + vec2(1.0, 0.0)), c = cell_value(i + vec2(0.0, 1.0)), d = cell_value(i + vec2(1.0, 1.0));
    float k = a - b - c + d;
    return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));
}
// The slope of two reliefs that scroll across each other, each of two sizes, less what is finer than a pixel (`px` of p)
vec2 relief(vec2 p, float t, float px) {
    vec4 w = 1.0 - smoothstep(vec4(0.3), vec4(0.7), px * vec4(0.55, 1.265, 1.4, 2.94));
    vec2 q = p * 0.55 + vec2(0.31, 0.12) * t;
    vec2 g = noise(q).yz * (0.55 * w.x);
    if (w.y > 0.0) g += noise(q * 2.3 + 5.1).yz * (0.44 * w.y);
    mat2 turned = mat2(0.8, 0.6, -0.6, 0.8);
    q = turned * (p * 1.4) + vec2(-0.21, 0.33) * (t * 1.3);
    vec2 h = noise(q).yz * (1.4 * w.z);
    if (w.w > 0.0) h += noise(q * 2.1 + 1.3).yz * (0.9 * w.w);
    return g * 0.5 + (transpose(turned) * h) * 0.22;
}

// Lava and mud: the texture pushed to and fro
vec2 flowing(vec2 uv, vec3 at, Glow g) {
    if (g.material != kLava && g.material != kMud) return uv;
    float t = light.sky.w * (g.material == kLava ? 1.0 : 0.3);
    vec2 d = vec2(sin(at.y * 0.21 + t * 0.6) + 0.5 * sin(at.x * 0.37 - t * 0.43), cos(at.x * 0.19 + t * 0.5) + 0.5 * cos(at.y * 0.31 + t * 0.71));
    return uv + d * (g.material == kLava ? 0.02 : 0.012 * g.b);
}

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
vec3 sky_seen(vec3 to, float rough) {
    float up = clamp(to.z * (2.0 - rough) + 0.25, 0.0, 1.0);
    return light.sky.rgb * mix(0.3, 1.0, up * up * (3.0 - 2.0 * up));
}

// `c` the pixel lit, `own` as the level's own colours make it, `t` its texture's, `lit` the light alone, `n` its face, `seen` the sun
vec3 made_of(Glow g, vec3 c, vec3 own, vec3 t, vec3 lit, vec3 from_eye, vec3 n, float seen) {
    vec3 to_eye = normalize(-from_eye), at = light.eye.xyz + from_eye;
    lit = clamp(lit, 0.0, 1.5);
    float facing = max(dot(n, to_eye), 0.0);
    vec3 back = reflect(-to_eye, n);
    if (g.material == kMetal) {  // a: 0 a mirror .. 1 brushed; b: how much of one
        float rough = clamp(g.a, 0.03, 1.0), gloss = 1.0 - rough;
        vec3 f0 = mix(vec3(0.04), clamp(t * (255.0 / 128.0), 0.0, 1.0), 0.85);
        float up = clamp(back.z * mix(1.0, 4.0, gloss * gloss) + 0.5, 0.0, 1.0);
        vec3 sky = light.sky.rgb * mix(0.25, 1.15, up * up * (3.0 - 2.0 * up)) * lit;
        // (it mirrors less where the sun does not reach)
        float sun = 1.0 - (1.0 - seen) * light.key_colour.w * light.sun.w;
        sun *= mix(1.0, smoothstep(-0.2, 0.2, dot(n, light.sun.xyz)), light.sun.w);
        vec3 mirrored = sky * fresnel(f0, facing) * mix(0.35, 1.5, gloss * gloss) * mix(0.35, 1.0, sun);
        return c * (1.0 - g.b * mix(0.25, 0.55, gloss)) + g.b * (highlights(from_eye, n, to_eye, seen, rough, f0) + mirrored);
    }
    if (g.material == kWet) {  // a: how wet; b: how rough
        float much = fresnel(vec3(0.04), facing).x;
        return c * (1.0 - 0.4 * g.a) + g.a * (highlights(from_eye, n, to_eye, seen, g.b, vec3(0.04)) + sky_seen(back, g.b) * lit * (much * 0.8));
    }
    if (g.material == kLava) {  // a: how bright; b: its pulse; c: from which brightness of its texture's
        vec2 size = fwidth(at.xy);
        n = normalize(n - vec3(relief(at.xy * 1.5, light.sky.w * 0.12, max(size.x, size.y) * 1.5) * 0.1, 0.0) * smoothstep(0.3, 0.7, n.z));
        float pulse = 1.0 + g.b * sin(light.sky.w * 0.8 + noise(at.xy * 0.08).x * 6.2832);
        float much = g.c > 0.0 ? smoothstep(g.c - 0.04, g.c + 0.04, max(t.r, max(t.g, t.b))) : 1.0;
        c *= 0.85 + 0.3 * clamp(dot(n, normalize(light.sun.xyz + vec3(0.0, 0.0, 0.5))), 0.0, 1.0);
        return mix(c, max(c, own * (g.a * pulse)), much);
    }
    // mud, a: how wet
    float much = fresnel(vec3(0.04), facing).x;
    return c * (1.0 - 0.25 * g.a) + g.a * (highlights(from_eye, n, to_eye, seen, 0.38, vec3(0.04)) * 0.8 + sky_seen(back, 0.5) * lit * (much * 0.5));
}
