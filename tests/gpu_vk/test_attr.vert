// a vertex stream with attributes (rac::gpu::VertexLayout 1: a vec4 position, an RGBA8 colour)
#version 450
layout(location = 0) in vec4 pos;
layout(location = 1) in vec4 rgba;
layout(location = 0) out vec4 colour;
layout(location = 1) out vec2 uv;
void main() {
    gl_Position = pos;
    colour = rgba;
    uv = vec2(0.0);
}
