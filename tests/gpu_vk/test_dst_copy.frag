// (shader 32) check 10's draw without dst_read: the target's pixel from a copy of the draw's rectangle bound as the frame
// (binding 9), at the fragment's position minus the copy's origin (push.ox, push.oy), plus the colour
#version 450
layout(set = 0, binding = 9) uniform sampler2D frame;
layout(push_constant) uniform Push { int ox; int oy; } push;
layout(location = 0) in vec4 colour;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 out_colour;
void main() {
    vec4 dst = texelFetch(frame, ivec2(gl_FragCoord.xy) - ivec2(push.ox, push.oy), 0);
    out_colour = vec4(dst.rgb + colour.rgb, 1.0);
}
