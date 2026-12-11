// the vertices pulled from buffer 0, by gl_VertexIndex
#version 450
struct Vertex { vec4 pos; vec4 colour; vec4 uv; };
layout(set = 0, binding = 0, std430) readonly buffer Vertices { Vertex v[]; } verts;
layout(location = 0) out vec4 colour;
layout(location = 1) out vec2 uv;
void main() {
    Vertex v = verts.v[gl_VertexIndex];
    gl_Position = v.pos;
    colour = v.colour;
    uv = v.uv.xy;
}
