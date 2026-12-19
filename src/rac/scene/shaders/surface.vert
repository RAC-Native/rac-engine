#version 450
// The surfaces' vertices (rac/scene/surface_renderer.h)
struct Vertex {
    float at[3];
    float uv[2];
    uint rgba;
    float clear;
    uint layers;
};
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;    // the fog's colour; the opacity (less than 0: the alpha's own)
    vec4 how;    // the least and the most the fog leaves, the alpha's cut, the way to the next texture
    uvec4 what;  // 1 a texture, 2 it turns into another, 4 its alpha counts, 8 solid, 16 it adds; the two layers
};
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 colour;
layout(location = 2) out float clear;

void main() {
    Vertex v = vertices[gl_VertexIndex];
    gl_Position = clip * vec4(v.at[0], v.at[1], v.at[2], 1.0);
    uv = vec2(v.uv[0], v.uv[1]);
    colour = unpackUnorm4x8(v.rgba) * (255.0 / 128.0);
    clear = v.clear;
}
