#version 450
#ifdef LIT
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
#endif
// The world's vertices (rac/scene/world_renderer.h): read from storage buffers, placed, morphed, lit by the level's colours.
// TERRAIN: the ground's, whose vertices go one by one, each by its own depth, to the middle of two of the next detail's.
// STAND_IN: a far shrub's picture, turned to the eye round the vertical. LIT: the pixels know where they are (light.glsl).
// SHINE: what mirrors (scene::ShineVertex), drawn again at the same depth: where its second picture is looked up.
// NEAR: two triangles per triangle (six on the ground), looked up in the same index buffer as the ordinary draw.
// CUT: nothing under a plane (View::cut).
// CAST (with TERRAIN): for a map of the sun's (rac/scene/cast.h): `clip` is the map's, `fog` gives the depth in the view.
#ifdef TERRAIN
struct Vertex { float px, py, pz, u, v; uint colour, layer, detail, parent_a, parent_b; };
#elif defined(SHINE)
struct Vertex { float px, py, pz, dx, dy, dz, u, v; uint colours, layer, normal, tint; };
#else
struct Vertex { float px, py, pz, dx, dy, dz, u, v; uint colours, layer; };
#endif
struct Place { float m[12]; };
struct Seen { uint instance, colours; float morph; uint alpha_clear; float sway_x, sway_y; };  // (alpha_clear: 16 bits each, its fade, what the fog leaves)
struct StandIn { float width, height; uint colour, local; };
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
layout(std430, binding = 1) readonly buffer Places { Place places[]; };
layout(std430, binding = 2) readonly buffer Colours { uint colours[]; };
layout(std430, binding = 3) readonly buffer SeenList { Seen seen[]; };
#ifdef STAND_IN
layout(std430, binding = 4) readonly buffer StandIns { StandIn stand_ins[]; };
#endif
#ifdef NEAR
layout(std430, binding = 5) readonly buffer Indices { uint indices[]; };
#endif
layout(push_constant) uniform Push {
    mat4 clip;        // world to clip; clip w is the depth in the view
    vec4 fog;         // near, 1 / (far - near), clear at near, clear at far (NEAR: xy are the near plane and vertex base instead)
    vec4 fog_colour;  // w: the opacity under which a cutout's pixels do not cover
    vec4 bands;       // (STAND_IN) the eye; (TERRAIN) where detail 0's vertices start to go, 1 / how long they take; the same for detail 1's
#ifdef CUT
    vec4 cut;
#elif defined(SHINE)
    vec4 how;         // 1: the clip's y goes down; the Mirror; its scale, its offset. (bands: the eye, how much evenly)
#endif
};
#ifdef CUT
out gl_PerVertex { vec4 gl_Position; float gl_ClipDistance[1]; };
#endif
vec2 moved(vec2 at, uint layer) {  // (scene::moved_layer)
    uint m = layer >> 11;
    if (m == 0u) return at;
    m = (m - 1u) * 16u;
    return at.x * vec2(uintBitsToFloat(colours[m]), uintBitsToFloat(colours[m + 1u])) + at.y * vec2(uintBitsToFloat(colours[m + 4u]), uintBitsToFloat(colours[m + 5u])) +
           vec2(uintBitsToFloat(colours[m + 12u]), uintBitsToFloat(colours[m + 13u]));
}
invariant gl_Position;
// (the colours and the fog go straight across the screen, as the original's)
layout(location = 0) out vec3 uvl;
layout(location = 1) noperspective out vec4 colour;
layout(location = 2) noperspective out float clear_;
// (what every one of these gives comes first, without a gap: Direct3D links by order, tools/d3d12/spirv_table.py's line_up)
#ifdef LIT
layout(location = 3) out vec3 from_eye;  // in the world
#endif

vec3 place(Place p, vec3 v) {
    return vec3(p.m[0], p.m[1], p.m[2]) * v.x + vec3(p.m[3], p.m[4], p.m[5]) * v.y + vec3(p.m[6], p.m[7], p.m[8]) * v.z +
           vec3(p.m[9], p.m[10], p.m[11]);
}
#ifdef SHINE
layout(location = 3) out vec2 picture;
layout(location = 4) flat out vec3 tint;
vec2 mirrored(Vertex v, Place p, vec3 at) {
    int w = int(v.normal);
    if (how.y == 3.0) return moved(vec2(float((w << 16) >> 16), float(w >> 16)) / 4096.0, v.layer);
    vec3 n = vec3(float((w << 21) >> 21) / 1024.0, float((w << 10) >> 21) / 1024.0, float(w >> 22) / 512.0);
    vec3 ax = vec3(p.m[0], p.m[1], p.m[2]), ay = vec3(p.m[3], p.m[4], p.m[5]), az = vec3(p.m[6], p.m[7], p.m[8]), to = vec3(p.m[9], p.m[10], p.m[11]) - bands.xyz;
    if (how.y == 1.0) {  // Round
        vec3 d = at - bands.xyz;
        d = normalize(vec3(dot(d, ax) / dot(ax, ax), dot(d, ay) / dot(ay, ay), dot(d, az) / dot(az, az)));
        vec3 r = d - 2.0 * dot(n, d) * n;
        return 0.5 + vec2(0.48, -0.48) * r.xy * inversesqrt(max(2.0 * r.z + 2.0, 1e-6));
    }
    vec3 right = normalize(vec3(clip[0][0], clip[1][0], clip[2][0])), down = normalize(vec3(clip[0][1], clip[1][1], clip[2][1])) * how.x;
    vec3 r = normalize(ax) * n.x + normalize(ay) * n.y + normalize(az) * n.z;
    if (how.y == 0.0) {  // Facing
        vec3 l = normalize(to);
        r = l - 2.0 * dot(r, l) * r;
    }
    return vec2(dot(right, r), dot(down, r)) * how.z + how.w;
}
#endif
#ifdef TERRAIN
struct Point { vec3 pos; vec4 colour; };
float gone(Vertex v, Place p) {  // how far on its way to its parents' middle
    if (v.detail > 1u) return 0.0;
    vec2 band = v.detail == 0u ? bands.xy : bands.zw;
#ifdef CAST
    return clamp((dot(fog, vec4(place(p, vec3(v.px, v.py, v.pz)), 1.0)) - band.x) * band.y, 0.0, 1.0);
#else
    return clamp(((clip * vec4(place(p, vec3(v.px, v.py, v.pz)), 1.0)).w - band.x) * band.y, 0.0, 1.0);
#endif
}
Point plain(Vertex v, uint first) { return Point(vec3(v.px, v.py, v.pz), unpackUnorm4x8(colours[first + v.colour])); }
Point middle(Point a, Point b) { return Point(0.5 * (a.pos + b.pos), 0.5 * (a.colour + b.colour)); }
Point towards(Point a, Point b, float t) { return Point(mix(a.pos, b.pos, t), mix(a.colour, b.colour, t)); }
Point coarse(uint i, Place p, uint first) {  // a parent: on its own way to detail 2's, which stay
    Vertex v = vertices[i];
    Point at = plain(v, first);
    float t = gone(v, p);
    return t > 0.0 ? towards(at, middle(plain(vertices[v.parent_a], first), plain(vertices[v.parent_b], first)), t) : at;
}
#endif
struct Corner {
    vec4 pos;
    vec3 tex;
    vec4 rgba;
    float clear;
#ifdef CUT
    float distance;
#endif
#ifdef LIT
    vec3 eye;
#endif
#ifdef SHINE
    vec2 uv;
    vec3 tint;
#endif
};

Corner corner(uint index, Seen s, Place p) {
    Vertex v = vertices[index];
    Corner c;
#ifdef TERRAIN
    Point at = plain(v, s.colours);
    if (s.morph > 0.0) {
        float t = gone(v, p);
        if (t > 0.0) at = towards(at, middle(coarse(v.parent_a, p, s.colours), coarse(v.parent_b, p, s.colours)), t);
    }
    vec3 world = place(p, at.pos);
    c.rgba = at.colour * (255.0 / 128.0);  // (the colours' 1.0 is 0x80)
#elif defined(STAND_IN)
    StandIn w = stand_ins[s.instance];
    vec3 world;
    if (w.local != 0u) {
        world = place(p, vec3(v.dx, v.dy, v.dz));
    } else {
        vec2 to = normalize(place(p, vec3(0.0)) - bands.xyz).xy;
        world = place(p, vec3(0.0)) + vec3(to * v.px + vec2(to.y, -to.x) * v.py * w.width, v.pz * w.height);
    }
    c.rgba = vec4(unpackUnorm4x8(w.colour).rgb * (255.0 / 128.0), 1.0);
#else
    vec3 world = place(p, vec3(v.px, v.py, v.pz) + vec3(v.dx, v.dy, v.dz) * s.morph);
    world.xy += vec2(s.sway_x, s.sway_y) * (world.z - p.m[11]);  // (the wind: by its height over its place)
#ifdef SHINE
    c.uv = mirrored(v, p, world);
    c.tint = unpackUnorm4x8(v.tint).rgb * (255.0 / 128.0);
#endif
    bool stays = (v.colours & 0x80000000u) != 0u;
    vec4 own = unpackUnorm4x8(colours[s.colours + (v.colours & (stays ? 0x7fffffffu : 1023u))]);
    if (!stays) {
        vec4 a = unpackUnorm4x8(colours[s.colours + ((v.colours >> 10) & 1023u)]);
        vec4 b = unpackUnorm4x8(colours[s.colours + ((v.colours >> 20) & 1023u)]);
        own = mix(own, 0.5 * (a + b), s.morph);
    }
    c.rgba = own * (255.0 / 128.0);  // (the colours' 1.0 is 0x80)
#endif
    c.pos = clip * vec4(world, 1.0);
#ifdef CUT
    c.distance = dot(cut, vec4(world, 1.0));
#endif
#ifdef LIT
    c.eye = world - light.eye.xyz;
#endif
    vec2 alpha_clear = unpackUnorm2x16(s.alpha_clear);
    c.rgba.a *= alpha_clear.x;
#ifdef CAST
    c.clear = 1.0;
#elif defined(TERRAIN)
#ifdef NEAR
    vec2 range = vec2(s.sway_x, s.sway_y);
#else
    vec2 range = fog.xy;
#endif
    c.clear = mix(fog.z, fog.w, clamp((c.pos.w - range.x) * range.y, 0.0, 1.0));
#else
    c.clear = alpha_clear.y;
#endif
#if defined(TERRAIN) || defined(STAND_IN) || defined(SHINE)
    c.tex = vec3(v.u, v.v, float(v.layer & 2047u));
#else
    c.tex = vec3(moved(vec2(v.u, v.v), v.layer), float(v.layer & 2047u));
#endif
    return c;
}

#ifdef NEAR
#ifdef TERRAIN
// The ground's VU program clips to the sides of the GS drawing area too. A new corner even far
// off screen changes a whole triangle's affine colour. Keep the polygon until all five cuts are done.
// Each plane adds at most one corner: eight corners, or six triangles in the fan.
const uint stride = 18u;
struct CutPoint { vec4 pos; vec3 weight; };

float side(vec4 p, int plane, float near_z) {
    if (plane == 4) return p.w - near_z;
    const float guard = 4.0;  // as in Frustum::box_clipped
    return guard * p.w + ((plane & 1) == 0 ? 1.0 : -1.0) * p[plane / 2];
}

Corner ground(Corner a, Corner b, Corner c, float near_z, uint k) {
    CutPoint points[8], next[8];
    // The clipping program takes the strip's newest corner first. The first surviving
    // corner anchors the fan, so changing this order changes the colour across a diagonal.
    points[0] = CutPoint(c.pos, vec3(0, 0, 1));
    points[1] = CutPoint(b.pos, vec3(0, 1, 0));
    points[2] = CutPoint(a.pos, vec3(1, 0, 0));
    int n = 3;
    for (int plane = 0; plane < 5; ++plane) {
        int count = 0;
        for (int j = 0; j < n; ++j) {
            CutPoint u = points[j], v = points[j + 1 == n ? 0 : j + 1];
            float du = side(u.pos, plane, near_z), dv = side(v.pos, plane, near_z);
            if (du >= 0.0) next[count++] = u;
            if ((du >= 0.0 && dv >= 0.0) || (du <= 0.0 && dv <= 0.0)) continue;
            // Keep the position itself: adjacent triangles have different barycentric bases.
            CutPoint s = du > 0.0 ? u : v, e = du > 0.0 ? v : u;
            float di = max(du, dv), t = di / (di - min(du, dv));
            vec4 pos = s.pos + (e.pos - s.pos) * t;
            if (plane == 4) pos.w = near_z;
            next[count++] = CutPoint(pos, s.weight + (e.weight - s.weight) * t);
        }
        n = count;
        if (n < 3) {
            a.pos = vec4(0, 0, 0, 1);
            return a;
        }
        for (int j = 0; j < n; ++j) points[j] = next[j];
    }

    // Swap each pair back to keep the input winding.
    uint fan = k / 3u, slot = k % 3u;
    CutPoint p = points[fan + 2u >= uint(n) || slot == 0u ? 0u : fan + 3u - slot];
    vec3 w = p.weight;
    a.pos = p.pos;
    a.rgba = w.x * a.rgba + w.y * b.rgba + w.z * c.rgba;
    a.tex = w.x * a.tex + w.y * b.tex + w.z * c.tex;
    a.clear = w.x * a.clear + w.y * b.clear + w.z * c.clear;
#ifdef CUT
    a.distance = w.x * a.distance + w.y * b.distance + w.z * c.distance;
#endif
#ifdef LIT
    a.eye = w.x * a.eye + w.y * b.eye + w.z * c.eye;
#endif
    return a;
}
#else
const uint stride = 6u;

// Always from inside to outside, even on an edge the next triangle walks the other way.
Corner crossing(Corner a, Corner b, float z) {
    float t = (a.pos.w - z) / (a.pos.w - b.pos.w);
    a.pos.xyz += (b.pos.xyz - a.pos.xyz) * t;
    a.pos.w = z;
    a.tex += (b.tex - a.tex) * t;
    a.rgba += (b.rgba - a.rgba) * t;
    a.clear += (b.clear - a.clear) * t;
#ifdef CUT
    a.distance += (b.distance - a.distance) * t;
#endif
#ifdef LIT
    a.eye += (b.eye - a.eye) * t;
#endif
#ifdef SHINE
    a.uv += (b.uv - a.uv) * t;
#endif
    return a;
}

#endif

Corner clipped(Seen s, Place p) {
    uint i = uint(gl_VertexIndex) / stride * 3u;
    uint base = floatBitsToUint(fog.y);
    Corner a = corner(base + indices[i], s, p);
    Corner b = corner(base + indices[i + 1u], s, p);
    Corner c = corner(base + indices[i + 2u], s, p);
    bool x = a.pos.w >= fog.x, y = b.pos.w >= fog.x, z = c.pos.w >= fog.x;
    uint k = uint(gl_VertexIndex) % stride;
    if (x && y && z) return k == 1u ? b : k == 2u ? c : a;
    if (!x && !y && !z) {
        a.pos = vec4(0.0, 0.0, 0.0, 1.0);
        return a;
    }

#ifdef TERRAIN
    return ground(a, b, c, fog.x, k);
#else
    // Walk AB, BC, CA in order. Each edge gives its start if inside, then its crossing if any.
    // The fan is 012, 023. Collapse a missing fourth corner onto the first.
    uint n = k < 3u ? k : k == 3u ? 0u : k - 2u;
    if (n == 3u && int(x) + int(y) + int(z) == 1) n = 0u;
    if (x && n-- == 0u) return a;
    if (x != y && n-- == 0u) return x ? crossing(a, b, fog.x) : crossing(b, a, fog.x);
    if (y && n-- == 0u) return b;
    if (y != z && n-- == 0u) return y ? crossing(b, c, fog.x) : crossing(c, b, fog.x);
    if (z && n == 0u) return c;
    return z ? crossing(c, a, fog.x) : crossing(a, c, fog.x);
#endif
}
#endif

void main() {
    Seen s = seen[gl_InstanceIndex];
    Place p = places[s.instance];
#ifdef NEAR
    Corner c = clipped(s, p);
#else
    Corner c = corner(uint(gl_VertexIndex), s, p);
#endif
    gl_Position = c.pos;
    uvl = c.tex;
    colour = c.rgba;
    clear_ = c.clear;
#ifdef CUT
    gl_ClipDistance[0] = c.distance;
#endif
#ifdef LIT
    from_eye = c.eye;
#endif
#ifdef SHINE
    picture = c.uv;
    tint = c.tint;
#endif
}
