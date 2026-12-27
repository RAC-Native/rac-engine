#version 450
#ifdef LIT
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
#endif
// The objects' vertices (rac/scene/object_renderer.h): posed by up to three of the object's joints, placed, lit by its three lights.
// Their pixels are the world's (world.frag; LIT: its OBJECT).
struct Vertex { float px, py, pz; uint normal; float u, v; uint colour, joints, weights, layer; };
struct Place { float m[12]; };
struct Object {
    Place place;
    float to_light[9], light[9], ambient[3], wrap[3];
    uint first_joint, last_joint;  // (first_joint ~0: rigid)
    uint tint;
    float opacity;
};
struct Seen { uint object; float clear; };
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
layout(std430, binding = 1) readonly buffer Objects { Object objects[]; };
layout(std430, binding = 2) readonly buffer Joints { Place joints[]; };
layout(std430, binding = 3) readonly buffer SeenList { Seen seen[]; };
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;
    vec4 bands;
#ifdef CUT
    vec4 cut;  // (View::cut)
#endif
};
#ifdef CUT
out gl_PerVertex { vec4 gl_Position; float gl_ClipDistance[1]; };
#endif
layout(location = 0) out vec3 uvl;
layout(location = 1) noperspective out vec4 colour;
layout(location = 2) noperspective out float clear_;
// (what every one of these gives comes first, without a gap: Direct3D links by order, tools/d3d12/spirv_table.py's line_up)
layout(location = 3) out vec4 colour_there;  // `colour` across the thing, for a triangle that is cut before the eye
layout(location = 4) out vec2 past;          // over 0 in all of such a triangle; its `clear_`
#ifdef LIT
layout(location = 5) out vec3 from_eye;  // in the world
layout(location = 6) noperspective out vec3 unkeyed;  // the colour without the first light's
#endif

vec3 turn(Place p, vec3 v) { return vec3(p.m[0], p.m[1], p.m[2]) * v.x + vec3(p.m[3], p.m[4], p.m[5]) * v.y + vec3(p.m[6], p.m[7], p.m[8]) * v.z; }
vec3 origin(Place p) { return vec3(p.m[9], p.m[10], p.m[11]); }

void main() {
    Vertex v = vertices[gl_VertexIndex];
    Seen s = seen[gl_InstanceIndex];
    Place place = objects[s.object].place;
    vec3 pos = vec3(v.px, v.py, v.pz), normal = unpackSnorm4x8(v.normal).xyz;
    uint first = objects[s.object].first_joint;
    if (first != ~0u) {
        vec2 w = unpackUnorm2x16(v.weights);
        vec3 weight = vec3(1.0 - w.x - w.y, w), p = vec3(0.0), n = vec3(0.0);
        for (int i = 0; i < 3; ++i) {
            if (weight[i] <= 0.0) continue;
            Place j = joints[first + min((v.joints >> (8 * i)) & 255u, objects[s.object].last_joint)];
            p += (turn(j, pos) + origin(j)) * weight[i];
            n += turn(j, normal) * weight[i];
        }
        pos = p, normal = n;
    }
    gl_Position = clip * vec4(turn(place, pos) + origin(place), 1.0);
#ifdef CUT
    gl_ClipDistance[0] = dot(cut, vec4(turn(place, pos) + origin(place), 1.0));
#endif
#ifdef LIT
    from_eye = turn(place, pos) + (origin(place) - light.eye.xyz);
#endif
    if ((v.layer & 0x80000000u) != 0u) {
        colour = unpackUnorm4x8(objects[s.object].tint) * (255.0 / 128.0);
#ifdef LIT
        unkeyed = colour.rgb;
#endif
    } else {
        normal = turn(place, normal);
        float len = length(normal);
        normal = len > 0.0 ? normal / len : vec3(0.0);
        vec3 light = vec3(objects[s.object].ambient[0], objects[s.object].ambient[1], objects[s.object].ambient[2]);
#ifdef LIT
        vec3 first = light;  // less what the first adds
#endif
        for (int i = 0; i < 3; ++i) {
            float d = dot(vec3(objects[s.object].to_light[3 * i], objects[s.object].to_light[3 * i + 1], objects[s.object].to_light[3 * i + 2]), normal);
            light += vec3(objects[s.object].light[3 * i], objects[s.object].light[3 * i + 1], objects[s.object].light[3 * i + 2]) * max(d, -d * objects[s.object].wrap[i]);
#ifdef LIT
            if (i == 0) first -= light;
#endif
        }
        colour = unpackUnorm4x8(v.colour) * (255.0 / 128.0);  // (the colours' 1.0 is 0x80)
#ifdef LIT
        unkeyed = colour.rgb * max(light + first, 0.0);
#endif
        colour.rgb *= max(light, 0.0);
    }
    colour.a *= objects[s.object].opacity;
    clear_ = s.clear;
    uvl = vec3(v.u, v.v, float(v.layer & 0x7fffffffu));
    colour_there = colour;
    past = vec2(gl_Position.w <= 0.0 ? 1.0 : 0.0, clear_);
}
