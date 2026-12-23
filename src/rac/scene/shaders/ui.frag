#version 450
// The interface's pixels, their colour by how much there is of it already (as effect.frag)
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    vec4 place;
    float cut;
    uint flags, layer;  // 1 the texture's colour, 2 its alpha, 4 the vertices' colour, 8 solid, 16 it adds
    float opacity;       // (less than 0: the alpha's own)
};
layout(location = 0) in vec3 uv;
layout(location = 1) in vec4 colour;
layout(location = 2) flat in vec4 cell;
layout(location = 0) out vec4 pixel;

void main() {
    vec4 c = vec4((flags & 4u) != 0u ? colour.rgb : vec3(1.0), colour.a);
    if ((flags & 3u) != 0u) {
        vec2 at = uv.xy / uv.z;
        vec4 t = texture(tex, vec3(cell.x <= cell.z ? clamp(at, cell.xy, cell.zw) : at, float(layer)));
        if ((flags & 1u) != 0u) c.rgb *= t.rgb;
        if ((flags & 2u) != 0u) c.a *= t.a;
    }
    if (c.a < cut) discard;
    float a = (flags & 8u) != 0u ? 1.0 : min(opacity < 0.0 ? c.a : opacity, 1.0);
    pixel = vec4(min(c.rgb, 1.0) * a, (flags & 16u) != 0u ? 0.0 : a);
}
