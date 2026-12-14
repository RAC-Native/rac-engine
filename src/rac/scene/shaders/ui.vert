#version 450
// The interface's vertices (rac/scene/ui_renderer.h)
struct Vertex {
    float at[2];
    float uv[2];
    float cell[4];
    uint rgba;
    float depth;
    float over;  // one over its distance
};
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
layout(push_constant) uniform Push {
    vec4 place;  // the sheet to clip space: x * x + y, y * z + w
    float cut;
    uint flags, layer;
    float opacity;
};
layout(location = 0) out vec3 uv;  // by `over`, and that
layout(location = 1) out vec4 colour;
layout(location = 2) flat out vec4 cell;

void main() {
    uint i = gl_VertexIndex;
    gl_Position = vec4(vertices[i].at[0] * place.x + place.y, vertices[i].at[1] * place.z + place.w, vertices[i].depth, 1.0);
    uv = vec3(vertices[i].uv[0], vertices[i].uv[1], 1.0) * vertices[i].over;
    colour = unpackUnorm4x8(vertices[i].rgba) * (255.0 / 128.0);
    cell = vec4(vertices[i].cell[0], vertices[i].cell[1], vertices[i].cell[2], vertices[i].cell[3]);
}
