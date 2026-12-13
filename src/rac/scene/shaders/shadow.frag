#version 450
// What lies in the shadow goes towards the colour by its alpha
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 colour;
};
layout(location = 0) out vec4 pixel;
void main() { pixel = colour; }
