#version 450
// A map kept between frames, into the one of this frame (rac/scene/kept_map.h): each of its texels falls on one of the kept map's, whose
// depth goes from the one's to the other's
layout(binding = 9) uniform sampler2D kept;
layout(push_constant) uniform Push {
    ivec2 from;   // the kept map's texel at this one's first
    vec2 depth;   // times, plus
};
void main() {
    gl_FragDepth = clamp(texelFetch(kept, ivec2(gl_FragCoord.xy) + from, 0).r * depth.x + depth.y, 0.0, 1.0);
}
