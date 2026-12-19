#version 450
// The sky's vertices (rac/scene/sky_renderer.h): directions from the eye, as far as the depth goes. SPRITE: the stars, each a square
// that faces the view, six vertices made here
#ifdef SPRITE
struct Sprite { float x, y, z, size, turn; uint rgba; };
layout(std430, binding = 0) readonly buffer Sprites { Sprite sprites[]; };
#else
struct Vertex { float x, y, z; uint rgba; float u, v; };
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
#endif
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 plane;  // what one unit across and one up are in clip space; the farthest depth; not 0: the shells' textures out of perspective
};
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 colour;
#ifndef SPRITE
layout(location = 2) noperspective out vec2 flat_uv;
layout(location = 3) noperspective out vec4 flat_colour;
#endif

void main() {
#ifdef SPRITE
    Sprite s = sprites[gl_VertexIndex / 6];
    int corner = int[6](0, 1, 2, 2, 1, 3)[gl_VertexIndex % 6];
    vec2 arm = s.size * vec2(cos(s.turn), sin(s.turn)), side = vec2(-arm.y, arm.x);
    gl_Position = clip * vec4(s.x, s.y, s.z, 0.0);
    gl_Position.xy += (corner == 0 ? arm : corner == 1 ? side : corner == 2 ? -side : -arm) * plane.xy;
    uv = vec2(corner & 1, corner >> 1);
    colour = unpackUnorm4x8(s.rgba) * (255.0 / 128.0);
#else
    Vertex v = vertices[gl_VertexIndex];
    gl_Position = clip * vec4(v.x, v.y, v.z, 0.0);
    uv = vec2(v.u, v.v);
    colour = unpackUnorm4x8(v.rgba);
    flat_uv = uv, flat_colour = colour;
#endif
    gl_Position.z = plane.z * gl_Position.w;
}
