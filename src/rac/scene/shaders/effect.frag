#version 450
// The effects' pixels, their colour by how much there is of it already: what covers leaves the rest of what is behind, what adds
// leaves all of it
layout(binding = 8) uniform sampler2DArray tex;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 colour;
layout(location = 2) flat in uvec2 how;
layout(location = 3) flat in vec4 haze;
layout(location = 0) out vec4 pixel;

void main() {
    vec4 c = colour;
    if ((how.x & 8u) != 0u) c *= texture(tex, vec3(uv, float(how.y)));
    c = min(c, 1.0);
    c.rgb = mix(c.rgb, haze.rgb, haze.a);
    pixel = vec4(c.rgb * c.a, (how.x & 4u) != 0u ? 0.0 : c.a);
}
