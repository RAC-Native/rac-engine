#version 450
// The effects' vertices (rac/scene/effect_renderer.h), six a quad
struct Quad {
    float at[3];
    uint flags;  // 1 facing, 2 a line, 4 it adds, 8 it has a texture, 16 a ribbon; from bit 24 the fog's part, of 255
    float corner[12];
    uint rgba[4];
    float uv[8];
    float fade[4];
    float nearest, ease, width;  // (ease: a ribbon's width at its end)
    uint layer;
};
layout(std430, binding = 0) readonly buffer Quads { Quad quads[]; };
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 plane;  // what one unit across and one up are in clip space; the nearest depth
    vec4 eye;
    vec4 fog;  // its colour
};
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 colour;
layout(location = 2) flat out uvec2 how;  // flags, layer
layout(location = 3) flat out vec4 haze;  // the fog's colour and its part

void main() {
    uint i = gl_VertexIndex / 6;
    uint c = uint[6](0u, 1u, 2u, 2u, 1u, 3u)[gl_VertexIndex % 6];
    vec3 at = vec3(quads[i].at[0], quads[i].at[1], quads[i].at[2]);
    uint flags = quads[i].flags;
    vec4 middle = clip * vec4(at, 1.0);
    float z = middle.w;
    float seen = min((z - quads[i].fade[0]) * quads[i].fade[1], (quads[i].fade[2] - z) * quads[i].fade[3]);
    how = uvec2(flags, quads[i].layer);
    haze = vec4(fog.rgb, float(flags >> 24) / 255.0);
    uint k = (flags & 18u) != 0u ? c >> 1 : c;  // (a line, a ribbon: their ends are corners 0 and 1, two vertices each)
    uv = vec2(quads[i].uv[2 * c], quads[i].uv[2 * c + 1]);
    colour = unpackUnorm4x8(quads[i].rgba[k]) * (255.0 / 128.0);
    colour.a *= clamp(seen, 0.0, 1.0);
    vec3 arm = vec3(quads[i].corner[3 * k], quads[i].corner[3 * k + 1], quads[i].corner[3 * k + 2]);
    if (seen <= 0.0 || z < quads[i].nearest) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // (nowhere)
    } else if ((flags & 1u) != 0u) {
        gl_Position = middle;
        gl_Position.xy += arm.xy * plane.xy * (z / (z + quads[i].ease));
    } else {
        if ((flags & 16u) != 0u) {
            vec3 along = vec3(quads[i].corner[3] - quads[i].corner[0], quads[i].corner[4] - quads[i].corner[1], quads[i].corner[5] - quads[i].corner[2]);
            vec3 side = cross(along, at - eye.xyz);
            float l = length(side);
            if (l > 0.0) arm += side * (((c & 1u) != 0u ? -1.0 : 1.0) * (k == 0u ? quads[i].width : quads[i].ease) / l);
        }
        gl_Position = clip * vec4(at + arm, 1.0);
        if ((flags & 2u) != 0u) {
            uint o = 1u - k;
            vec4 end = clip * vec4(at + vec3(quads[i].corner[3 * o], quads[i].corner[3 * o + 1], quads[i].corner[3 * o + 2]), 1.0);
            if (min(end.w, gl_Position.w) < plane.z) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                return;
            }
            float aspect = abs(plane.y / plane.x);
            vec2 along = (end.xy / end.w - gl_Position.xy / gl_Position.w) * vec2(aspect, 1.0);
            vec2 side = length(along) > 0.0 ? normalize(vec2(-along.y, along.x)) : vec2(0.0, 1.0);
            // (the other end sees its way turned over, so its sides are too)
            gl_Position.xy += side * vec2(1.0 / aspect, 1.0) * (((c & 1u) != 0u) != (k != 0u) ? 1.0 : -1.0) * quads[i].width * gl_Position.w;
        }
    }
}
