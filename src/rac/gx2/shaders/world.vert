#version 330 core
// The world's vertices on the Wii U's GX2 (rac/gx2/gpu_gx2_device.h): rac/scene/shaders/world.vert's (which says what each thing is), written
// for this GPU: the vertices and what is seen come as attributes (the fetch shader reads them; world.vert pulls some 30 words from storage
// buffers, one texture fetch each), a place as three RGBA32F texels, the colours as RGBA8 ones. The same pictures. TERRAIN, STAND_IN: as there.
// STILL: what morphs nowhere, from the smaller vertices of rac/scene/world_still.h; the same numbers in the end (measured on a console, a frame
// of 950,000 triangles without its pixels: 6.9 ms from the others, 3.1 from these)
//
// The names are the device's contract (gpu_gx2_device.cpp): rac_v<B>_<stride>_<offset> an attribute by vertex of storage buffer B,
// rac_i<B>_<stride>_<offset> by instance (its type the attribute's; _n16: two unorm of 16 bits, _s16: of 16 bits with a sign, as the number they
// are), rac_buf_<B> the buffer's words (R32UI, 2048
// a row), rac_buf4u_<B> and rac_buf4f_<B> its words and its floats by four (512 a row), rac_buf8_<B> its bytes, 0..1, by four (2048 a row).
// Not here: a texture that moves (scene::moved_layer), the lit, cut, cast and shining variants; StandIn::local (a far
// picture with corners of its own, which a game asks for with GcTables::local_shrub_quads): here it still turns to the eye
#extension GL_ARB_shader_bit_encoding : enable

layout(std140) uniform Push {
    mat4 clip;        // world to clip; clip w is the depth in the view
    vec4 fog;         // near, 1 / (far - near), clear at near, clear at far
    vec4 fog_colour;  // w: the opacity under which a cutout's pixels do not cover
    vec4 bands;       // (STAND_IN) the eye; (TERRAIN) where detail 0's vertices start to go, 1 / how long they take; the same for detail 1's
};
#ifdef TERRAIN
in vec3 rac_v0_40_0;    // where it is
in vec2 rac_v0_40_12;   // u, v
in uvec3 rac_v0_40_20;  // its colour, its layer, its detail
in uvec2 rac_v0_40_32;  // its parents
uniform usampler2D rac_buf4u_0;
#elif defined(STAND_IN)
in vec3 rac_v0_40_0;
in vec2 rac_v0_40_24;
in uvec2 rac_v0_40_32;
uniform usampler2D rac_buf_4;
#elif defined(STILL)
in vec4 rac_v0_16_0_s16;  // where it is, in 1024ths; its layer
in vec2 rac_v0_16_8_s16;  // u, v, in 4096ths
in uint rac_v0_16_12;     // its colour
#else
in vec3 rac_v0_40_0;
in vec3 rac_v0_40_12;   // what the next detail's shape adds
in vec2 rac_v0_40_24;   // u, v
in uvec2 rac_v0_40_32;  // its colours, its layer
#endif
// (Seen: rac/scene/world_renderer.cpp)
in uvec2 rac_i3_24_0;     // its instance, its first colour
#ifndef STILL
in float rac_i3_24_8;     // how far to the next detail
#endif
in vec2 rac_i3_24_12_n16; // its fade, what the fog leaves
#if !defined(TERRAIN) && !defined(STAND_IN)
in vec2 rac_i3_24_16;     // the wind's
#endif
uniform sampler2D rac_buf4f_1;
#ifndef STAND_IN
uniform sampler2D rac_buf8_2;
#endif

out vec4 uvlc;                  // u, v, the layer, what the fog leaves
noperspective out vec4 colour;  // (straight across the screen, as the original's)

vec4 colour_at(uint i) {
#ifdef STAND_IN
    return vec4(1.0);
#else
    return texelFetch(rac_buf8_2, ivec2(int(i & 2047u), int(i >> 11u)), 0);
#endif
}
#ifdef TERRAIN
// A vertex of the buffer's (scene::TerrainVertex, ten words): three texels, its first word their first or their third
uvec4 texel_at(uint i) { return texelFetch(rac_buf4u_0, ivec2(int(i & 511u), int(i >> 9u)), 0); }
uint first_texel(uint vertex) { return (vertex * 5u) >> 1u; }
vec3 place(bool odd, uvec4 a, uvec4 b) { return uintBitsToFloat(odd ? uvec3(a.zw, b.x) : a.xyz); }
#endif

void main() {
    uint at0 = (rac_i3_24_0.x << 1u) + rac_i3_24_0.x;
    uvec3 texel = uvec3(at0, at0 + 1u, at0 + 2u);
    uvec3 column = texel & 511u, row = texel >> 9u;
    vec4 q0 = texelFetch(rac_buf4f_1, ivec2(int(column.x), int(row.x)), 0);
    vec4 q1 = texelFetch(rac_buf4f_1, ivec2(int(column.y), int(row.y)), 0);
    vec4 q2 = texelFetch(rac_buf4f_1, ivec2(int(column.z), int(row.z)), 0);
    vec3 ax = q0.xyz, ay = vec3(q0.w, q1.xy), az = vec3(q1.zw, q2.x), to = q2.yzw;
#ifdef TERRAIN
    vec3 own = rac_v0_40_0;
    uint first = rac_i3_24_0.y;
    vec4 lit = colour_at(first + rac_v0_40_20.x);
    // On its way to the middle of its parents, which may be on theirs (detail 2's stay). Both parents at once, and what is read in few
    // goes: this GPU waits at each change between working out and reading (a loop of two and reads by words: 69 of its clauses; so: 24)
    vec4 depth = vec4(clip[0].w, clip[1].w, clip[2].w, clip[3].w);
    vec4 far_ = vec4(dot(depth.xyz, ax), dot(depth.xyz, ay), dot(depth.xyz, az), dot(depth.xyz, to) + depth.w);  // (of a thing's own point)
    vec2 since = vec2(dot(far_, vec4(own, 1.0))) - bands.xz;  // (into detail 0's band and into detail 1's: no branch to choose between uniforms)
    since *= bands.yw;
    float t = clamp(rac_v0_40_20.z == 0u ? since.x : since.y, 0.0, 1.0);
    if (rac_i3_24_8 > 0.0 && rac_v0_40_20.z < 2u && t > 0.0) {
        uvec2 p = uvec2(first_texel(rac_v0_40_32.x), first_texel(rac_v0_40_32.y));
        bool odd0 = (rac_v0_40_32.x & 1u) != 0u, odd1 = (rac_v0_40_32.y & 1u) != 0u;
        uvec4 a0 = texel_at(p.x), a1 = texel_at(p.x + 1u), a2 = texel_at(p.x + 2u);
        uvec4 b0 = texel_at(p.y), b1 = texel_at(p.y + 1u), b2 = texel_at(p.y + 2u);
        vec3 pos0 = place(odd0, a0, a1), pos1 = place(odd1, b0, b1);
        uvec2 detail = uvec2(odd0 ? a2.y : a1.w, odd1 ? b2.y : b1.w);
        uvec4 parents = uvec4(odd0 ? a2.zw : a2.xy, odd1 ? b2.zw : b2.xy);
        vec4 col0 = colour_at(first + (odd0 ? a1.w : a1.y)), col1 = colour_at(first + (odd1 ? b1.w : b1.y));
        vec2 far0 = (vec2(dot(far_, vec4(pos0, 1.0))) - bands.xz) * bands.yw, far1 = (vec2(dot(far_, vec4(pos1, 1.0))) - bands.xz) * bands.yw;
        vec2 s = clamp(vec2(detail.x == 0u ? far0.x : far0.y, detail.y == 0u ? far1.x : far1.y), 0.0, 1.0);
        s = vec2(detail.x < 2u ? s.x : 0.0, detail.y < 2u ? s.y : 0.0);
        if (s.x + s.y > 0.0) {  // (one that stays has 0 and 0 for parents: read, not used)
            uvec4 q = uvec4(first_texel(parents.x), first_texel(parents.y), first_texel(parents.z), first_texel(parents.w));
            uvec4 c0 = texel_at(q.x), c1 = texel_at(q.x + 1u), d0 = texel_at(q.y), d1 = texel_at(q.y + 1u);
            uvec4 e0 = texel_at(q.z), e1 = texel_at(q.z + 1u), f0 = texel_at(q.w), f1 = texel_at(q.w + 1u);
            bvec4 odd = notEqual(parents & 1u, uvec4(0u));
            pos0 = mix(pos0, 0.5 * (place(odd.x, c0, c1) + place(odd.y, d0, d1)), s.x);
            pos1 = mix(pos1, 0.5 * (place(odd.z, e0, e1) + place(odd.w, f0, f1)), s.y);
            vec4 col2 = colour_at(first + (odd.x ? c1.w : c1.y)), col3 = colour_at(first + (odd.y ? d1.w : d1.y));
            vec4 col4 = colour_at(first + (odd.z ? e1.w : e1.y)), col5 = colour_at(first + (odd.w ? f1.w : f1.y));
            col0 = mix(col0, 0.5 * (col2 + col3), s.x);
            col1 = mix(col1, 0.5 * (col4 + col5), s.y);
        }
        own = mix(own, 0.5 * (pos0 + pos1), t);
        lit = mix(lit, 0.5 * (col0 + col1), t);
    }
    vec3 at = ax * own.x + ay * own.y + az * own.z + to;
    gl_Position = clip * vec4(at, 1.0);
    float clear_ = mix(fog.z, fog.w, clamp((gl_Position.w - fog.x) * fog.y, 0.0, 1.0));
    colour = lit * (255.0 / 128.0);  // (the colours' 1.0 is 0x80)
    uvlc = vec4(rac_v0_40_12, float(rac_v0_40_20.y & 2047u), clear_);
#elif defined(STAND_IN)
    uint w = rac_i3_24_0.x << 2u;
    uint y = w >> 11u, x = w & 2047u;
    float wide = uintBitsToFloat(texelFetch(rac_buf_4, ivec2(int(x), int(y)), 0).x);
    float high = uintBitsToFloat(texelFetch(rac_buf_4, ivec2(int(x + 1u), int(y)), 0).x);
    uint rgb = texelFetch(rac_buf_4, ivec2(int(x + 2u), int(y)), 0).x;
    vec2 away = normalize(to - bands.xyz).xy;
    vec3 v = rac_v0_40_0;
    vec3 at = to + vec3(away * v.x + vec2(away.y, -away.x) * v.y * wide, v.z * high);
    gl_Position = clip * vec4(at, 1.0);
    colour = vec4(vec3(float(rgb & 255u), float((rgb >> 8u) & 255u), float((rgb >> 16u) & 255u)) * (1.0 / 128.0), 1.0);
    uvlc = vec4(rac_v0_40_24, float(rac_v0_40_32.y & 2047u), rac_i3_24_12_n16.y);
#elif defined(STILL)
    vec3 v = rac_v0_16_0_s16.xyz * (1.0 / 1024.0);
    vec3 at = ax * v.x + ay * v.y + az * v.z + to;
    at.xy += rac_i3_24_16 * (at.z - to.z);  // (the wind)
    gl_Position = clip * vec4(at, 1.0);
    colour = colour_at(rac_i3_24_0.y + rac_v0_16_12) * (255.0 / 128.0);
    uvlc = vec4(rac_v0_16_8_s16 * (1.0 / 4096.0), rac_v0_16_0_s16.w, rac_i3_24_12_n16.y);
#else
    float morph = rac_i3_24_8;
    vec3 v = rac_v0_40_0 + rac_v0_40_12 * morph;
    vec3 at = ax * v.x + ay * v.y + az * v.z + to;
    at.xy += rac_i3_24_16 * (at.z - to.z);  // (the wind: by its height over its place)
    gl_Position = clip * vec4(at, 1.0);
    // (its own colour and the two whose mean it goes to; one that stays - the top bit - is all three)
    uint c = rac_v0_40_32.x, first = rac_i3_24_0.y;
    uint stays = uint(int(c) >> 31);
    uint one = c & (1023u | (stays & 0x7fffffffu));  // (not stays >> 1: the same, but Cemu 2.6 shifts the top bit in)
    uvec2 two = ((uvec2(c >> 10u, c >> 20u) & 1023u) & ~stays) | (one & stays);
    vec4 own = colour_at(first + one);
    colour = mix(own, 0.5 * (colour_at(first + two.x) + colour_at(first + two.y)), morph) * (255.0 / 128.0);  // (the colours' 1.0 is 0x80)
    uvlc = vec4(rac_v0_40_24, float(rac_v0_40_32.y & 2047u), rac_i3_24_12_n16.y);
#endif
    colour.a *= rac_i3_24_12_n16.x;
}
