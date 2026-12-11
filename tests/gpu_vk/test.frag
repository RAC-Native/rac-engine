// mode 0: the colour; 1: times the texture array's layer push.layer at mip push.lod; 2: the inline data's colour (binding 10,
// entry push.layer); 3: the frame (binding 9) at uv; 4: the second frame (binding 11) at uv, mip push.lod
#version 450
layout(set = 0, binding = 8) uniform sampler2DArray tex;
layout(set = 0, binding = 9) uniform sampler2D frame;
layout(set = 0, binding = 10, std430) readonly buffer Inline { vec4 c[]; } inl;
layout(set = 0, binding = 11) uniform sampler2D frame1;
layout(push_constant) uniform Push { uint mode; uint layer; float lod; } push;
layout(location = 0) in vec4 colour;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 out_colour;
void main() {
    if (push.mode == 1u) out_colour = colour * textureLod(tex, vec3(uv, float(push.layer)), push.lod);
    else if (push.mode == 2u) out_colour = inl.c[push.layer];
    else if (push.mode == 3u) out_colour = texture(frame, uv);
    else if (push.mode == 4u) out_colour = textureLod(frame1, uv, push.lod);
    else out_colour = colour;
}
