#version 450
// The sky's pixels. SPRITE: light added to what is behind, as much as its alpha says (which may be over 1)
layout(binding = 8) uniform sampler2DArray tex;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 colour;
#ifndef SPRITE
layout(location = 2) noperspective in vec2 flat_uv;
layout(location = 3) noperspective in vec4 flat_colour;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 plane;
};
#endif
layout(location = 0) out vec4 pixel;

void main() {
#ifdef SPRITE
    vec4 c = texture(tex, vec3(uv, 0.0)) * colour;
    pixel = vec4(min(c.rgb, 1.0) * c.a, 0.0);
#else
    pixel = texture(tex, vec3(plane.w != 0.0 ? flat_uv : uv, 0.0)) * (plane.w != 0.0 ? flat_colour : colour);
#endif
}
