#version 450
// The shadows' volumes (rac/scene/shadow_renderer.h): their faces in the world, only counted. COVER: one triangle over the viewport
layout(std430, binding = 0) readonly buffer Points { float points[]; };
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 colour;
};

void main() {
#ifdef COVER
    gl_Position = vec4(vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2)) * 2.0 - 1.0, 0.0, 1.0);
#else
    uint at = 3u * uint(gl_VertexIndex);
    gl_Position = clip * vec4(points[at], points[at + 1u], points[at + 2u], 1.0);
#endif
}
