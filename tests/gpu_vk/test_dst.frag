// (shader 31, PipeKey::reads_target) the target's pixel plus the colour (Deadlocked's TfragFragmentDst: C = Ad)
#version 450
layout(input_attachment_index = 0, set = 1, binding = 0) uniform subpassInput dst;
layout(location = 0) in vec4 colour;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 out_colour;
void main() { out_colour = vec4(subpassLoad(dst).rgb + colour.rgb, 1.0); }
