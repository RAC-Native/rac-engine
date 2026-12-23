#version 450
// What a map of the sun's holds is its depths alone (rac/scene/cast.h). CUTOUT: only where the thing covers.
#ifdef CUTOUT
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;  // w: the opacity from which a pixel covers
};
layout(location = 0) in vec3 uvl;
layout(location = 1) noperspective in vec4 colour;
#endif
void main() {
#ifdef CUTOUT
    if (texture(tex, uvl).a * colour.a < fog_colour.w) discard;
#endif
}
