#version 450
// The vertices of a surface with moving pictures over its colour (SurfaceBatch::layers; rac/scene/surface_renderer.h)
struct Vertex {
    float at[3];
    float uv[2];
    uint rgba;
    float clear;
    uint layers;
};
layout(std430, binding = 0) readonly buffer Vertices { Vertex vertices[]; };
layout(std430, binding = 1) readonly buffer Layers { vec4 layers[]; };  // four a surface: where each is, how large
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 how;
    uvec4 what;  // as surface.vert's; 32 four pictures, else two; 64 they take; the texture's layer; the first of `layers`
};
layout(location = 0) out vec4 uv01;
layout(location = 1) out vec4 uv23;
layout(location = 2) out vec4 colour;
layout(location = 3) out vec4 over;
layout(location = 4) out float clear;

void main() {
    Vertex v = vertices[gl_VertexIndex];
    gl_Position = clip * vec4(v.at[0], v.at[1], v.at[2], 1.0);
    vec2 uv = vec2(v.uv[0], v.uv[1]);
    vec4 l0 = layers[what.z], l1 = layers[what.z + 1u], l2 = layers[what.z + 2u], l3 = layers[what.z + 3u];
    uv01 = vec4(uv * l0.z + l0.xy, uv * l1.z + l1.xy);
    uv23 = vec4(uv * l2.z + l2.xy, uv * l3.z + l3.xy);
    colour = unpackUnorm4x8(v.rgba) * (255.0 / 128.0);
    over = unpackUnorm4x8(v.layers) * (255.0 / 128.0);
    clear = v.clear;
}
