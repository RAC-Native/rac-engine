// tests/gpu_vk/checks.h: the rac::gpu::Device self-test's checks, the same for every device (tests/gpu_vk: Vulkan;
// tests/gpu_metal: Metal). The shaders are 10 (compute), 20 (vertex), 30 (fragment): test.{comp,vert,frag}, test.metal.
// Deadlocked's --mrp-selftest's three checks (deadlocked-native-game 8fb60ae src/render/mrp/mrp_selftest.cpp) with its
// numbers, then the facade's: the inline data, two views by viewport, a blit to a picture sampled as the frame, a rectangle.
#pragma once

#include <rac/facade/gpu_device.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace gpu_test {

using namespace rac::gpu;

inline int g_failed = 0;
inline void check(bool ok, const char* what) {
    std::printf("[gpu-selftest] %s: %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++g_failed;
}
struct Vertex {
    float pos[4], colour[4], uv[4];
};
struct FragPush {
    std::uint32_t mode, layer;
    float lod;
};
template <class T>
void set_push(Bindings& b, const T& p) {
    std::memcpy(b.push, &p, sizeof p);
    b.push_size = sizeof p;
}
inline std::uint32_t pixel(const Buffer* rb, std::uint32_t w, std::uint32_t x, std::uint32_t y) {
    std::uint32_t v;
    std::memcpy(&v, rb->ptr + (y * w + x) * 4, 4);
    return v;
}
// Shader 21 and VertexLayout 1: a stream of these
struct AttrVertex {
    float pos[4];
    std::uint32_t rgba;
};
inline VertexLayout attr_layout() {
    VertexLayout l;
    l.stride = sizeof(AttrVertex);
    l.count = 2;
    l.attrs[0] = {0, VertexFormat::F32x4, 0};
    l.attrs[1] = {1, VertexFormat::U8x4Norm, 16};
    return l;
}
// VertexLayout 2 (shader 21 too): the position from stream 0 (AttrVertex's), the colour from stream 1, one a instance
inline VertexLayout inst_layout() {
    VertexLayout l;
    l.stride = sizeof(AttrVertex);
    l.count = 2;
    l.attrs[0] = {0, VertexFormat::F32x4, 0, 0};
    l.attrs[1] = {1, VertexFormat::U8x4Norm, 0, 1};
    l.stride1 = 4;
    l.instance1 = 1;
    return l;
}
struct Timed {
    int n = 0, bad = 0;
};
inline Timed g_timed;
inline std::vector<std::uint8_t> g_cache;  // (the pipeline cache's data after the checks)
inline void on_time(void*, int lane, const char* name, double b, double e, double submit) {
    ++g_timed.n;
    if (!(e >= b) || submit <= 0 || name == nullptr || lane < 1 || lane > 2) ++g_timed.bad;
    std::printf("[gpu-selftest]   pass %s (lane %d): %.3f ms\n", name != nullptr ? name : "?", lane, e - b);
}
inline std::vector<char> load(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

// The checks on an initialised device; the number that failed
inline int run_checks(Device& d) {
    Device* dev = &d;
    g_failed = 0;
    constexpr std::uint32_t n = 1000, W = 64;
    Buffer* in = dev->make_buffer(BufferKind::Storage, n * 4);
    Buffer* out = dev->make_buffer(BufferKind::Storage, n * 4);
    Buffer* verts = dev->make_buffer(BufferKind::Storage, 16 * sizeof(Vertex));
    Buffer* staging = dev->make_buffer(BufferKind::Staging, 4096);
    Buffer* rb[6];
    for (Buffer*& r : rb) r = dev->make_buffer(BufferKind::Readback, W * W * 4);
    Image* target = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Image* target2 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Image* target3 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Image* target4 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Image* target5 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Image* target6 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Buffer* stream = dev->make_buffer(BufferKind::Vertex, 3 * sizeof(AttrVertex));
    Image* small = dev->make_image(ImageKind::Picture, W / 2, W / 2, 1, 1);
    Image* depth = dev->make_image(ImageKind::Depth, W, W, 1, 1);
    Image* tex = dev->make_image(ImageKind::Texture, 4, 4, 2, 3);
    // (14.) a one-layer texture bound as the frame, nearest and linear (Bindings::frame_sampler)
    Image* tex1 = dev->make_image(ImageKind::Texture, 2, 1, 1, 1);
    Image* target7 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Image* target8 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Buffer* rb14[2] = {dev->make_buffer(BufferKind::Readback, W * W * 4), dev->make_buffer(BufferKind::Readback, W * W * 4)};
    // (15.) the alpha's own blend operation (PipeKey::alpha_op)
    Image* target9 = dev->make_image(ImageKind::Target, W, W, 1, 1);
    Buffer* rb15 = dev->make_buffer(BufferKind::Readback, W * W * 4);
    // (16.) two vertex streams, the second one a instance; the depth's state changed between draws of one pipeline; an inline id
    Buffer* inst = dev->make_buffer(BufferKind::Vertex, 8);
    Image* t16[3] = {dev->make_image(ImageKind::Target, W, W, 1, 1), dev->make_image(ImageKind::Target, W, W, 1, 1),
                     dev->make_image(ImageKind::Target, W, W, 1, 1)};
    Image* depth16 = dev->make_image(ImageKind::Depth, W, W, 1, 1);
    Buffer* rb16[3] = {dev->make_buffer(BufferKind::Readback, W * W * 4), dev->make_buffer(BufferKind::Readback, W * W * 4),
                       dev->make_buffer(BufferKind::Readback, W * W * 4)};
    // (17., Caps::color_formats) the Color images drawn into, make_mips, and sampled as the second frame (Bindings::frame1)
    const bool colors = dev->caps().color_formats;
    Image* c17[3] = {};  // RGBA16F 4x4 with 3 mips, R8, RG16F
    Image* t17[4] = {};
    Buffer* rb17[4] = {};
    if (colors) {
        c17[0] = dev->make_image(ImageKind::ColorF16, 4, 4, 1, 3);
        c17[1] = dev->make_image(ImageKind::ColorR8, 4, 4, 1, 1);
        c17[2] = dev->make_image(ImageKind::ColorRG16F, 4, 4, 1, 1);
        for (int i = 0; i < 4; ++i) t17[i] = dev->make_image(ImageKind::Target, W, W, 1, 1), rb17[i] = dev->make_buffer(BufferKind::Readback, W * W * 4);
    }
    {
        const std::uint32_t rg[2] = {0xff0000ffu, 0xff00ff00u};  // red, green
        std::memcpy(inst->ptr, rg, sizeof rg);
    }
    auto* f = reinterpret_cast<float*>(in->ptr);
    for (std::uint32_t i = 0; i < n; ++i) f[i] = static_cast<float>(i) - 300.0f;
    const Vertex v[] = {
        {{-1, -1, 0.5f, 1}, {1, 0, 0, 1}, {}},  {{1, -1, 0.5f, 1}, {1, 0, 0, 1}, {}},  {{-1, 1, 0.5f, 1}, {1, 0, 0, 1}, {}},   // red, top-left half
        {{-1, -1, 0.75f, 1}, {0, 1, 0, 1}, {}}, {{3, -1, 0.75f, 1}, {0, 1, 0, 1}, {}}, {{-1, 3, 0.75f, 1}, {0, 1, 0, 1}, {}},  // green, all
        {{-1, -1, 0.5f, 1}, {1, 1, 1, 1}, {0, 0, 0, 0}}, {{3, -1, 0.5f, 1}, {1, 1, 1, 1}, {2, 0, 0, 0}}, {{-1, 3, 0.5f, 1}, {1, 1, 1, 1}, {0, 2, 0, 0}},
        // (6.) the winding: the left half's triangle top-left, top-right, bottom-left (red), the right half's the other way (green)
        {{-1, -1, 0.5f, 1}, {1, 0, 0, 1}, {}}, {{0, -1, 0.5f, 1}, {1, 0, 0, 1}, {}}, {{-1, 1, 0.5f, 1}, {1, 0, 0, 1}, {}},
        {{0, -1, 0.5f, 1}, {0, 1, 0, 1}, {}},  {{0, 1, 0.5f, 1}, {0, 1, 0, 1}, {}},  {{1, -1, 0.5f, 1}, {0, 1, 0, 1}, {}},
    };
    const AttrVertex av[] = {{{-1, -1, 0, 1}, 0xffffff00u}, {{3, -1, 0, 1}, 0xffffff00u}, {{-1, 3, 0, 1}, 0xffffff00u}};  // cyan
    std::memcpy(stream->ptr, av, sizeof av);
    std::memcpy(verts->ptr, v, sizeof v);
    std::uint64_t off = 0, offs[2][3];
    for (std::uint32_t layer = 0; layer < 2; ++layer)
        for (std::uint32_t mip = 0; mip < 3; ++mip) {
            const std::uint32_t side = 4u >> mip;
            const std::uint32_t c = layer == 1 && mip == 1 ? 0xffff0000u : 0xff000000u | (0x101010u * (layer * 3 + mip + 1));
            for (std::uint32_t i = 0; i < side * side; ++i) std::memcpy(staging->ptr + off + i * 4, &c, 4);
            offs[layer][mip] = off;
            off += 256;
        }
    const std::uint32_t two[2] = {0xff0000ffu, 0xffff0000u};  // (14.) red, blue
    std::memcpy(staging->ptr + 2048, two, sizeof two);
    const float inline_colours[2][4] = {{0, 0, 1, 1}, {1, 1, 0, 1}};  // blue, yellow

    g_timed = {};
    const bool timed = dev->caps().timestamps;
    dev->set_gpu_time(on_time, nullptr);
    dev->begin_slot(0);
    dev->pass_begin(1, "draws");
    {
        Bindings b;
        b.buffers[0] = in;
        b.buffers[1] = out;
        struct {
            float add;
            std::uint32_t n;
        } p{0.5f, n};
        set_push(b, p);
        dev->dispatch(10, b, (n + 63) / 64, 1, 1);
        dev->barrier_compute_to_draw();
    }
    for (std::uint32_t layer = 0; layer < 2; ++layer)
        for (std::uint32_t mip = 0; mip < 3; ++mip) dev->upload_image(tex, layer, mip, staging, offs[layer][mip]);
    dev->sample(tex);
    const float clear[4] = {0, 0, 0, 1}, clear_depth = 1.0f;
    PipeKey k;
    k.vs = 20, k.fs = 30;
    PipeKey ka = k;
    ka.vs = 21;
    ka.vertex_layout = 1;
    PipeKey kc = k;
    kc.cull = 1;
    {
        const PipeKey warm[] = {k, ka, kc};
        dev->warm_pipelines(warm, 3);
    }
    {  // 2. the depth test
        dev->begin_rendering(target, depth, clear, &clear_depth);
        PipeKey kd = k;
        kd.depth_test = 1 /* VK_COMPARE_OP_LESS */ + 1;
        kd.depth_write = 1;
        Bindings b;
        b.buffers[0] = verts;
        set_push(b, FragPush{0, 0, 0});
        check(dev->draw(kd, b, 0, 3), "the red triangle drawn");
        check(dev->draw(kd, b, 3, 3), "the green triangle drawn");
        dev->end_rendering();
    }
    {  // 3. the texture array; 4. the inline data, two views
        dev->begin_rendering(target2, nullptr, clear, nullptr);
        Bindings b;
        b.buffers[0] = verts;
        b.texture = tex;
        set_push(b, FragPush{1, 1, 1.0f});
        check(dev->draw(k, b, 6, 3), "the textured triangle drawn");
        dev->end_rendering();
        dev->begin_rendering(target3, nullptr, clear, nullptr);
        for (std::uint32_t view = 0; view < 2; ++view) {
            dev->set_viewport(static_cast<float>(view * W / 2), 0, W / 2.0f, W, 0, 1);
            dev->set_scissor({static_cast<std::int32_t>(view * W / 2), 0, W / 2, W});
            Bindings bi;
            bi.buffers[0] = verts;
            bi.inline_data = inline_colours;
            bi.inline_size = sizeof inline_colours;
            set_push(bi, FragPush{2, view, 0});
            check(dev->draw(k, bi, 3, 3), "a view's triangle drawn (inline data)");
        }
        dev->end_rendering();
    }
    {  // 5. a blit down to a picture, then sampled as the frame; a rectangle read back
        dev->blit_image(target3, {0, 0, W, W}, small, {0, 0, W / 2, W / 2}, false);
        dev->sample(small);
        dev->begin_rendering(target4, nullptr, clear, nullptr);
        Bindings b;
        b.buffers[0] = verts;
        b.frame = small;
        set_push(b, FragPush{3, 0, 0});
        check(dev->draw(k, b, 6, 3), "the frame sampled");
        dev->end_rendering();
    }
    {  // 14. a one-layer texture as the frame: nearest (the default frame_sampler), then linear
        dev->upload_image(tex1, 0, 0, staging, 2048);
        dev->sample(tex1);
        for (int lin = 0; lin < 2; ++lin) {
            dev->begin_rendering(lin == 0 ? target7 : target8, nullptr, clear, nullptr);
            Bindings b;
            b.buffers[0] = verts;
            b.frame = tex1;
            b.frame_sampler.linear = static_cast<std::uint8_t>(lin);
            set_push(b, FragPush{3, 0, 0});
            check(dev->draw(k, b, 6, 3), lin == 0 ? "14. a texture sampled as the frame (nearest)" : "14. a texture sampled as the frame (linear)");
            dev->end_rendering();
        }
    }
    {  // 15. green on white, the colour reverse-subtracted (white - green: magenta), the alpha added (the source's: 1)
        const float white[4] = {1, 1, 1, 1};
        dev->begin_rendering(target9, nullptr, white, nullptr);
        PipeKey kb = k;
        kb.blend = 1;
        kb.blend_op = 2;  // VK_BLEND_OP_REVERSE_SUBTRACT
        kb.src = kb.dst = 1;  // VK_BLEND_FACTOR_ONE
        kb.src_a = 1, kb.dst_a = 0;
        kb.alpha_op = 0 /* VK_BLEND_OP_ADD */ + 1;
        Bindings b;
        b.buffers[0] = verts;
        set_push(b, FragPush{0, 0, 0});
        check(dev->draw(kb, b, 3, 3), "15. a triangle blended, the alpha's operation its own");
        dev->end_rendering();
    }
    {  // 16. two streams, the second one a instance: instance 1's colour (green) for all three vertices
        dev->begin_rendering(t16[0], nullptr, clear, nullptr);
        PipeKey ki = k;
        ki.vs = 21;
        ki.vertex_layout = 2;
        Bindings b;
        b.vertices = stream;
        b.vertices1 = inst;
        set_push(b, FragPush{0, 0, 0});
        check(dev->draw_instanced(ki, b, nullptr, 0, 3, 0, 1, 1), "16. an instanced draw from two streams");
        dev->end_rendering();
    }
    {  // 16. green behind (less, written), then red in front with greater (not written): red fails where it overlaps
        dev->begin_rendering(t16[1], depth16, clear, &clear_depth);
        PipeKey kd = k;
        kd.depth_test = 1 /* VK_COMPARE_OP_LESS */ + 1;
        kd.depth_write = 1;
        Bindings b;
        b.buffers[0] = verts;
        set_push(b, FragPush{0, 0, 0});
        check(dev->draw(kd, b, 3, 3), "16. green drawn (less, written)");
        kd.depth_test = 4 /* VK_COMPARE_OP_GREATER */ + 1;
        kd.depth_write = 0;
        check(dev->draw(kd, b, 0, 3), "16. red drawn (greater)");
        dev->end_rendering();
    }
    {  // 16. an inline id given again: the first draw's data, not the bytes given (the game's promise: the same)
        dev->begin_rendering(t16[2], nullptr, clear, nullptr);
        const float reds[2][4] = {{1, 0, 0, 1}, {1, 0, 0, 1}};
        for (std::uint32_t view = 0; view < 2; ++view) {
            dev->set_viewport(static_cast<float>(view * W / 2), 0, W / 2.0f, W, 0, 1);
            dev->set_scissor({static_cast<std::int32_t>(view * W / 2), 0, W / 2, W});
            Bindings bi;
            bi.buffers[0] = verts;
            bi.inline_data = view == 0 ? inline_colours : reds;
            bi.inline_size = sizeof inline_colours;
            bi.inline_id = 7;
            set_push(bi, FragPush{2, view, 0});
            check(dev->draw(k, bi, 3, 3), "16. a view drawn (inline id 7)");
        }
        dev->end_rendering();
    }
    {  // 6. a vertex stream with attributes; the winding (cull back: counter-clockwise in Vulkan's framebuffer is the front)
        dev->begin_rendering(target5, nullptr, clear, nullptr);
        Bindings b;
        b.vertices = stream;
        set_push(b, FragPush{0, 0, 0});
        check(dev->draw(ka, b, 0, 3), "the stream's triangle drawn");
        dev->end_rendering();
        dev->begin_rendering(target6, nullptr, clear, nullptr);
        Bindings bc;
        bc.buffers[0] = verts;
        set_push(bc, FragPush{0, 0, 0});
        check(dev->draw(kc, bc, 9, 6), "the two windings drawn, back faces culled");
        dev->end_rendering();
    }
    if (colors) {  // 17. green into the RGBA16F image's left half, its mips made; white into the R8 and RG16F images; each sampled
        for (int i = 0; i < 3; ++i) {
            dev->begin_rendering(c17[i], nullptr, clear, nullptr);
            if (i == 0) dev->set_viewport(0, 0, 2, 4, 0, 1);
            Bindings b;
            b.buffers[0] = verts;
            set_push(b, FragPush{0, 0, 0});
            check(dev->draw(k, b, i == 0 ? 3 : 6, 3), "17. a Color image drawn into");
            dev->end_rendering();
            if (i == 0) dev->make_mips(c17[0]);
            dev->sample(c17[i]);
        }
        const Image* src[4] = {c17[0], c17[0], c17[1], c17[2]};
        const float lod[4] = {0, 2, 0, 0};
        for (int i = 0; i < 4; ++i) {
            dev->begin_rendering(t17[i], nullptr, clear, nullptr);
            Bindings b;
            b.buffers[0] = verts;
            b.frame1 = src[i];
            set_push(b, FragPush{4, 0, lod[i]});
            check(dev->draw(k, b, 6, 3), "17. a Color image sampled as the second frame");
            dev->end_rendering();
        }
    }
    dev->pass_begin(2, "copies");
    Buffer* rb6 = dev->make_buffer(BufferKind::Readback, W * W * 4);
    Buffer* rb7 = dev->make_buffer(BufferKind::Readback, W * W * 4);
    dev->read_image(target5, rb6, 0);
    dev->read_image(target6, rb7, 0);
    dev->read_image(target, rb[0], 0);
    dev->read_image(depth, rb[1], 0);
    dev->read_image(target2, rb[2], 0);
    dev->read_image(target3, rb[3], 0);
    dev->read_image(target4, rb[4], 0);
    dev->read_rect(target3, {W / 2, 8, 4, 4}, rb[5], 0);
    dev->read_image(target7, rb14[0], 0);
    dev->read_image(target8, rb14[1], 0);
    dev->read_image(target9, rb15, 0);
    for (int i = 0; i < 3; ++i) dev->read_image(t16[i], rb16[i], 0);
    if (colors)
        for (int i = 0; i < 4; ++i) dev->read_image(t17[i], rb17[i], 0);
    dev->submit_slot(0);
    dev->wait_slot(0);

    bool ok = true;
    const auto* o = reinterpret_cast<const float*>(out->ptr);
    for (std::uint32_t i = 0; i < n && ok; ++i) ok = o[i] == f[i] * 2.0f + 0.5f;
    check(ok, "1. the dispatch's 1000 results");
    check(pixel(rb[0], W, 10, 10) == 0xff0000ffu && pixel(rb[0], W, 54, 54) == 0xff00ff00u, "2. red in front, green behind (the depth test)");
    float d0, d1;
    std::memcpy(&d0, rb[1]->ptr + (10 * W + 10) * 4, 4);
    std::memcpy(&d1, rb[1]->ptr + (54 * W + 54) * 4, 4);
    check(std::fabs(d0 - 0.5f) < 1e-6f && std::fabs(d1 - 0.75f) < 1e-6f, "2. the depth read back");
    check(pixel(rb[2], W, 32, 32) == 0xffff0000u, "3. the texture array's layer 1, mip 1 (blue)");
    check(pixel(rb[3], W, 10, 32) == 0xffff0000u && pixel(rb[3], W, 50, 32) == 0xff00ffffu, "4. two views: blue left, yellow right (inline data)");
    check(pixel(rb[4], W, 10, 32) == 0xffff0000u && pixel(rb[4], W, 50, 32) == 0xff00ffffu, "5. the blit to a picture, sampled as the frame");
    check(pixel(rb[5], 4, 0, 0) == 0xff00ffffu && pixel(rb[5], 4, 3, 3) == 0xff00ffffu, "5. a rectangle read back");
    {
        const std::uint32_t mid = pixel(rb14[1], W, W / 2, 8), r = mid & 0xff, bl = (mid >> 16) & 0xff;
        check(pixel(rb14[0], W, 10, 8) == 0xff0000ffu && pixel(rb14[0], W, 50, 8) == 0xffff0000u, "14. nearest: red left, blue right");
        check(r > 100 && r < 156 && bl > 100 && bl < 156 && (pixel(rb14[1], W, 0, 8) & 0xff) >= 0xf8,
              "14. linear: red and blue mixed in the middle, red at the left edge (clamped)");
        std::printf("[gpu-selftest]   14. linear middle %08x\n", mid);
    }
    check(pixel(rb15, W, 32, 32) == 0xffff00ffu, "15. white - green = magenta, the alpha added (1), not subtracted (0)");
    check(pixel(rb16[0], W, 32, 32) == 0xff00ff00u, "16. two streams: instance 1's colour (green), per instance");
    check(pixel(rb16[1], W, 10, 10) == 0xff00ff00u, "16. the depth's compare changed between draws (red failed greater)");
    check(pixel(rb16[2], W, 10, 32) == 0xffff0000u && pixel(rb16[2], W, 50, 32) == 0xff00ffffu, "16. the inline id: the first data kept (blue, yellow)");
    std::printf("[gpu-selftest]   16. %08x %08x %08x %08x\n", pixel(rb16[0], W, 32, 32), pixel(rb16[1], W, 10, 10), pixel(rb16[2], W, 10, 32),
                pixel(rb16[2], W, 50, 32));
    if (colors) {
        const std::uint32_t m = pixel(rb17[1], W, 32, 32), g = (m >> 8) & 0xff;
        check(pixel(rb17[0], W, 10, 32) == 0xff00ff00u && pixel(rb17[0], W, 50, 32) == 0xff000000u, "17. RGBA16F: green left, black right (mip 0)");
        check((m & 0xff) == 0 && ((m >> 16) & 0xff) == 0 && g >= 120 && g <= 136, "17. make_mips: mip 2 the mean, half green");
        check(pixel(rb17[2], W, 32, 32) == 0xff0000ffu, "17. R8: white drawn, sampled as red");
        check(pixel(rb17[3], W, 32, 32) == 0xff00ffffu, "17. RG16F: white drawn, sampled as yellow");
        std::printf("[gpu-selftest]   17. %08x %08x | %08x | %08x %08x\n", pixel(rb17[0], W, 10, 32), pixel(rb17[0], W, 50, 32), m,
                    pixel(rb17[2], W, 32, 32), pixel(rb17[3], W, 32, 32));
    } else {
        std::printf("[gpu-selftest]   17. (no Caps::color_formats: not run)\n");
    }
    check(pixel(rb6, W, 32, 32) == 0xffffff00u, "6. a vertex stream with attributes (cyan)");
    check(pixel(rb7, W, 8, 16) == 0xff000000u && pixel(rb7, W, 40, 16) == 0xff00ff00u, "6. cull back: the left (clockwise on screen) culled, the right kept");
    // (Vulkan: one a pass; Metal: one a command buffer, where its GPU clock is given)
    if (timed) check(g_timed.bad == 0 && (g_timed.n == 2 || (std::strcmp(dev->tag(), "gpu-mtl") == 0 && g_timed.n <= 1)), "7. the passes' GPU times");
    g_cache = dev->pipeline_cache_data();
    check(std::strcmp(dev->tag(), "gpu-vk") != 0 || !g_cache.empty(), "8. the pipeline cache's data");
    std::printf("[gpu-selftest]   winding %08x %08x, pipeline cache %zu bytes, %d timed passes\n", pixel(rb7, W, 8, 16), pixel(rb7, W, 40, 16), g_cache.size(), g_timed.n);
    std::printf("[gpu-selftest]   pixels %08x %08x | %08x | %08x %08x | %08x %08x\n", pixel(rb[0], W, 10, 10), pixel(rb[0], W, 54, 54), pixel(rb[2], W, 32, 32),
                pixel(rb[3], W, 10, 32), pixel(rb[3], W, 50, 32), pixel(rb[4], W, 10, 32), pixel(rb[4], W, 50, 32));
    for (Buffer* x : {in, out, verts, staging, rb[0], rb[1], rb[2], rb[3], rb[4], rb[5]}) dev->destroy(x);
    for (Buffer* x : {stream, rb6, rb7, rb14[0], rb14[1], rb15, inst, rb16[0], rb16[1], rb16[2]}) dev->destroy(x);
    for (Image* x : {t16[0], t16[1], t16[2], depth16}) dev->destroy(x);
    for (Image* x : c17)
        if (x != nullptr) dev->destroy(x);
    for (int i = 0; i < 4; ++i)
        if (t17[i] != nullptr) dev->destroy(t17[i]), dev->destroy(rb17[i]);
    for (Image* x : {target, target2, target3, target4, target5, target6, target7, target8, target9, small, depth, tex, tex1}) dev->destroy(x);
    return g_failed;
}

}  // namespace gpu_test
