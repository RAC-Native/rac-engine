#version 450
#ifdef LIT
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
#endif
// The world's vertices (rac/scene/world_renderer.h): read from storage buffers, placed, morphed, lit by the level's colours.
// TERRAIN: the ground's, whose vertices go one by one, each by its own depth, to the middle of two of the next detail's.
// STAND_IN: a far shrub's picture, turned to the eye round the vertical. LIT: the pixels know where they are (light.glsl).
// SHINE: what mirrors (scene::ShineVertex), drawn again at the same depth: where its second picture is looked up.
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
struct StandIn { float width, height; uint colour, pad; };
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
layout(std430, binding = 1) readonly buffer Places { Place places[]; };
layout(std430, binding = 2) readonly buffer Colours { uint colours[]; };
layout(std430, binding = 3) readonly buffer SeenList { Seen seen[]; };
#ifdef STAND_IN
layout(std430, binding = 4) readonly buffer StandIns { StandIn stand_ins[]; };
#endif
layout(push_constant) uniform Push {
    mat4 clip;        // world to clip; clip w is the depth in the view
    vec4 fog;         // near, 1 / (far - near), clear at near, clear at far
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
#define KEEP(at) gl_Position = clip * vec4(at, 1.0), gl_ClipDistance[0] = dot(cut, vec4(at, 1.0))
#else
#define KEEP(at) gl_Position = clip * vec4(at, 1.0)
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
layout(location = 3) out vec4 colour_there;  // `colour` across the thing, for a triangle that is cut before the eye
layout(location = 4) out vec2 past;          // over 0 in all of such a triangle; its `clear_`
#ifdef LIT
layout(location = 5) out vec3 from_eye;  // in the world
#endif

vec3 place(Place p, vec3 v) {
    return vec3(p.m[0], p.m[1], p.m[2]) * v.x + vec3(p.m[3], p.m[4], p.m[5]) * v.y + vec3(p.m[6], p.m[7], p.m[8]) * v.z +
           vec3(p.m[9], p.m[10], p.m[11]);
}
#ifdef SHINE
layout(location = 5) out vec2 picture;
layout(location = 6) flat out vec3 tint;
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
void main() {
    Vertex v = vertices[gl_VertexIndex];
    Seen s = seen[gl_InstanceIndex];
    Place p = places[s.instance];
#ifdef TERRAIN
    Point at = plain(v, s.colours);
    if (s.morph > 0.0) {
        float t = gone(v, p);
        if (t > 0.0) at = towards(at, middle(coarse(v.parent_a, p, s.colours), coarse(v.parent_b, p, s.colours)), t);
    }
    KEEP(place(p, at.pos));
#ifdef LIT
    from_eye = place(p, at.pos) - light.eye.xyz;
#endif
    colour = at.colour * (255.0 / 128.0);  // (the colours' 1.0 is 0x80)
#elif defined(STAND_IN)
    StandIn w = stand_ins[s.instance];
    vec2 to = normalize(place(p, vec3(0.0)) - bands.xyz).xy;
    KEEP(place(p, vec3(0.0)) + vec3(to * v.px + vec2(to.y, -to.x) * v.py * w.width, v.pz * w.height));
#ifdef LIT
    from_eye = place(p, vec3(0.0)) + vec3(to * v.px + vec2(to.y, -to.x) * v.py * w.width, v.pz * w.height) - light.eye.xyz;
#endif
    colour = vec4(unpackUnorm4x8(w.colour).rgb * (255.0 / 128.0), 1.0);
#else
    vec3 at = place(p, vec3(v.px, v.py, v.pz) + vec3(v.dx, v.dy, v.dz) * s.morph);
    at.xy += vec2(s.sway_x, s.sway_y) * (at.z - p.m[11]);  // (the wind: by its height over its place)
    KEEP(at);
#ifdef LIT
    from_eye = at - light.eye.xyz;
#endif
#ifdef SHINE
    picture = mirrored(v, p, at);
    tint = unpackUnorm4x8(v.tint).rgb * (255.0 / 128.0);
#endif
    bool stays = (v.colours & 0x80000000u) != 0u;
    vec4 own = unpackUnorm4x8(colours[s.colours + (v.colours & (stays ? 0x7fffffffu : 1023u))]);
    if (!stays) {
        vec4 a = unpackUnorm4x8(colours[s.colours + ((v.colours >> 10) & 1023u)]);
        vec4 b = unpackUnorm4x8(colours[s.colours + ((v.colours >> 20) & 1023u)]);
        own = mix(own, 0.5 * (a + b), s.morph);
    }
    colour = own * (255.0 / 128.0);  // (the colours' 1.0 is 0x80)
#endif
    vec2 alpha_clear = unpackUnorm2x16(s.alpha_clear);
    colour.a *= alpha_clear.x;
#ifdef CAST
    clear_ = 1.0;
#elif defined(TERRAIN)
    clear_ = mix(fog.z, fog.w, clamp((gl_Position.w - fog.x) * fog.y, 0.0, 1.0));
#else
    clear_ = alpha_clear.y;
#endif
#if defined(TERRAIN) || defined(STAND_IN) || defined(SHINE)
    uvl = vec3(v.u, v.v, float(v.layer & 2047u));
#else
    uvl = vec3(moved(vec2(v.u, v.v), v.layer), float(v.layer & 2047u));
#endif
    colour_there = colour;
    past = vec2(gl_Position.w <= 0.0 ? 1.0 : 0.0, clear_);
}
