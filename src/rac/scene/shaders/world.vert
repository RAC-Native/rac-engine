#version 450
// The world's vertices (rac/scene/world_renderer.h): read from storage buffers, placed, morphed, lit by the level's colours.
struct Vertex { float px, py, pz, dx, dy, dz, u, v; uint colours, layer; };
struct Place { float m[12]; };
struct Seen { uint instance, colours; float morph, alpha; };
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
layout(std430, binding = 1) readonly buffer Places { Place places[]; };
layout(std430, binding = 2) readonly buffer Colours { uint colours[]; };
layout(std430, binding = 3) readonly buffer SeenList { Seen seen[]; };
layout(push_constant) uniform Push {
    mat4 clip;        // world to clip; clip w is the depth in the view
    vec4 fog;         // near, 1 / (far - near), clear at near, clear at far
    vec4 fog_colour;  // w: the morph's kind: 0 the instance's, 1 each vertex's by its depth
    vec4 morph;       // (kind 1) start, 1 / length
};
layout(location = 0) out vec3 uvl;
layout(location = 1) out vec4 colour;
layout(location = 2) out float clear_;

vec3 place(Place p, vec3 v) {
    return vec3(p.m[0], p.m[1], p.m[2]) * v.x + vec3(p.m[3], p.m[4], p.m[5]) * v.y + vec3(p.m[6], p.m[7], p.m[8]) * v.z +
           vec3(p.m[9], p.m[10], p.m[11]);
}
void main() {
    Vertex v = vertices[gl_VertexIndex];
    Seen s = seen[gl_InstanceIndex];
    Place p = places[s.instance];
    vec3 base = vec3(v.px, v.py, v.pz);
    float morph_ = s.morph;
    if (fog_colour.w != 0.0) morph_ = s.morph * clamp(((clip * vec4(place(p, base), 1.0)).w - morph.x) * morph.y, 0.0, 1.0);
    gl_Position = clip * vec4(place(p, base + vec3(v.dx, v.dy, v.dz) * morph_), 1.0);
    vec4 c0 = unpackUnorm4x8(colours[s.colours + (v.colours & 1023u)]);
    vec4 c1 = unpackUnorm4x8(colours[s.colours + ((v.colours >> 10) & 1023u)]);
    vec4 c2 = unpackUnorm4x8(colours[s.colours + ((v.colours >> 20) & 1023u)]);
    // (the colours' 1.0 is 0x80)
    colour = mix(c0, 0.5 * (c1 + c2), morph_) * (255.0 / 128.0);
    colour.a *= s.alpha;
    clear_ = mix(fog.z, fog.w, clamp((gl_Position.w - fog.x) * fog.y, 0.0, 1.0));
    uvl = vec3(v.u, v.v, float(v.layer));
}
