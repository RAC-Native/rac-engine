// tests/gpu_metal/test.metal: tests/gpu_vk's test.{comp,vert,frag} in MSL, on rac::mtl's bindings (gpu_metal_device.h).
// The vertex function writes y up (Metal's clip space) from the facade's y down.
#include <metal_stdlib>
using namespace metal;

struct CompPush { float add; uint n; };
kernel void test_comp(device const float* src [[buffer(0)]], device float* dst [[buffer(1)]], constant CompPush& push [[buffer(8)]],
                      uint i [[thread_position_in_grid]]) {
    if (i < push.n) dst[i] = src[i] * 2.0 + push.add;
}

struct Vertex { float4 pos; float4 colour; float4 uv; };
struct VOut { float4 pos [[position]]; float4 colour; float2 uv; };
vertex VOut test_vert(device const Vertex* verts [[buffer(0)]], uint vid [[vertex_id]]) {
    Vertex v = verts[vid];
    VOut o;
    o.pos = float4(v.pos.x, -v.pos.y, v.pos.z, v.pos.w);
    o.colour = v.colour;
    o.uv = v.uv.xy;
    return o;
}

struct AttrIn { float4 pos [[attribute(0)]]; float4 rgba [[attribute(1)]]; };
vertex VOut test_vert_attr(AttrIn v [[stage_in]]) {  // (rac::gpu::VertexLayout 1, the stream at [[buffer(16)]])
    VOut o;
    o.pos = float4(v.pos.x, -v.pos.y, v.pos.z, v.pos.w);
    o.colour = v.rgba;
    o.uv = float2(0.0);
    return o;
}

struct FragPush { uint mode; uint layer; float lod; };
fragment float4 test_frag(VOut in [[stage_in]], constant FragPush& push [[buffer(8)]], constant float4* inl [[buffer(10)]],
                          texture2d_array<float> tex [[texture(0)]], sampler ts [[sampler(0)]],
                          texture2d<float> frame [[texture(1)]], sampler fs [[sampler(1)]],
                          texture2d<float> frame1 [[texture(2)]], sampler f1s [[sampler(2)]]) {
    if (push.mode == 1u) return in.colour * tex.sample(ts, in.uv, push.layer, level(push.lod));
    if (push.mode == 2u) return inl[push.layer];
    if (push.mode == 3u) return frame.sample(fs, in.uv);
    if (push.mode == 4u) return frame1.sample(f1s, in.uv, level(push.lod));
    return in.colour;
}

// (tests/gpu_vk/test_indirect.comp, shader 11) the draws written by a compute pass (MTLDrawPrimitivesIndirectArguments)
struct IndPush { uint first; uint n; };
kernel void test_indirect(device uint* cmds [[buffer(0)]], constant IndPush& push [[buffer(8)]], uint i [[thread_position_in_grid]]) {
    if (i < push.n) {
        cmds[i * 4u] = 3u;
        cmds[i * 4u + 1u] = 1u;
        cmds[i * 4u + 2u] = push.first + 3u * i;
        cmds[i * 4u + 3u] = 0u;
    }
}

// (tests/gpu_vk/test_dst.frag, shader 31) the target's pixel (framebuffer fetch) plus the colour
fragment float4 test_dst(VOut in [[stage_in]], float4 dst [[color(0)]]) { return float4(dst.rgb + in.colour.rgb, 1.0); }

// (tests/gpu_vk/test_dst_copy.frag, shader 32) without framebuffer fetch: the target's pixel from a copy bound as the frame
struct CopyPush { int ox; int oy; };
fragment float4 test_dst_copy(VOut in [[stage_in]], constant CopyPush& push [[buffer(8)]], texture2d<float> frame [[texture(1)]]) {
    const float4 dst = frame.read(uint2(int2(in.pos.xy) - int2(push.ox, push.oy)));
    return float4(dst.rgb + in.colour.rgb, 1.0);
}
