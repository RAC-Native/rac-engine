#version 450
// The sky's pixels. SPRITE: light added to what is behind, as much as its alpha says (which may be over 1)
layout(binding = 8) uniform sampler2DArray tex;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 colour;
layout(location = 0) out vec4 pixel;

void main() {
    vec4 c = texture(tex, vec3(uv, 0.0)) * colour;
#ifdef SPRITE
    pixel = vec4(min(c.rgb, 1.0) * c.a, 0.0);
#else
    pixel = c;
#endif
}
