#version 450
// A movie's pixels (rac/scene/movie_renderer.h). CONVERT: from the decoder's planes, pixel by pixel, as the console's IPU (BT.601 in its
// integers); without: the converted picture over the view
#ifdef CONVERT
layout(std430, binding = 0) readonly buffer Planes { uint words[]; };
layout(push_constant) uniform Push {
    int first;  // bytes
    int width, height;
};
#else
layout(binding = 9) uniform sampler2D frame;
#endif
layout(location = 0) in vec2 at;
layout(location = 0) out vec4 pixel;

#ifdef CONVERT
int plane(int i) { return int(words[(first + i) >> 2] >> (((first + i) & 3) * 8) & 255u); }
#endif

void main() {
#ifdef CONVERT
    ivec2 p = ivec2(gl_FragCoord.xy);
    int half_width = (width + 1) / 2, chroma = width * height + (p.y / 2) * half_width + p.x / 2;
    int l = (plane(p.y * width + p.x) - 16) * 149 + 64;
    int u = plane(chroma) - 128, v = plane(chroma + half_width * ((height + 1) / 2)) - 128;
    pixel = vec4(vec3(clamp(ivec3(l + 204 * v, l - 50 * u - 104 * v, l + 258 * u) >> 7, 0, 255)) / 255.0, 1.0);
#else
    pixel = vec4(texture(frame, at).rgb, 1.0);
#endif
}
