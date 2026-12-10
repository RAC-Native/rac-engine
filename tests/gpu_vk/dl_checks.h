// tests/gpu_vk/dl_checks.h: Deadlocked's renderer on rac::gpu::Device (DESIGN.md 12.2). Its MRP device
// (deadlocked-native-game 8fb60ae src/render/mrp/mrp_device.h, MrpDevice; read only) call by call on the facade:
//   make_buffer / make_image / destroy           the same (MrpImageKind::Target, Depth, TextureArray, Picture: Target, Depth,
//                                                Texture, Picture)
//   upload_texture, ready_texture                upload_image, sample (checks.h 3.)
//   dispatch, barrier_compute_to_draw            the same (checks.h 1.; 9. below: the draws written by the dispatch)
//   draw_indirect                                the same (9.)
//   MrpBindings::reads_target, dst_read()        PipeKey::reads_target, Caps::dst_read (10.); without it, the fallback
//                                                (10b., every device): the draw's rectangle copied to a Picture, read as the frame
//   MrpBindings::blend_const, frame              Bindings::blend_const, frame (checks.h 5.)
//   push-chosen sampling (linear / nearest)      Bindings::sampler
//   clear_image (a depth image: rgba[0])         clear_image, clear_depth (11.)
//   copy_regions (MrpCopy)                       copy_regions (CopyRegion) (11.)
//   upload_rows / read_rows at a scale            upload_rect + blit_image (nearest) / blit_image + read_rect: the game's, on
//                                                the facade (12., gpu-device.md section 3: the GS's rows stay the game's)
//   set_viewport / set_scissor                   the same: its split screen's views, up to four (13., RAC_GAME_MAX_VIEWS 4)
//   wrap_image, picture, begin_external          the same calls; not run here (another device's objects: the composite)
// The shaders: 11 (test_indirect.comp), 31 (test_dst.frag), 32 (test_dst_copy.frag) beside checks.h's.
#pragma once

#include "checks.h"

namespace gpu_test {

// (12.) Deadlocked's upload_rows: rows [y0, y1) of `w` pixels from `src` into `target` at `scale`, through `scratch` (its top
// left, unscaled) blitted up with nearest
inline void dl_upload_rows(Device& d, Image* target, Image* scratch, const Buffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0,
                           std::uint32_t y1, std::uint32_t scale) {
    if (scale == 1) return d.upload_rect(target, {0, static_cast<std::int32_t>(y0), w, y1 - y0}, src, off);
    d.upload_rect(scratch, {0, 0, w, y1 - y0}, src, off);
    d.blit_image(scratch, {0, 0, w, y1 - y0}, target, {0, static_cast<std::int32_t>(y0 * scale), w * scale, (y1 - y0) * scale}, false);
}
// (12.) read_rows: blitted down (nearest) into `scratch`, then read
inline void dl_read_rows(Device& d, Image* target, Image* scratch, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, std::uint32_t scale,
                         Buffer* dst, std::uint64_t off) {
    if (scale == 1) return d.read_rect(target, {0, static_cast<std::int32_t>(y0), w, y1 - y0}, dst, off);
    d.blit_image(target, {0, static_cast<std::int32_t>(y0 * scale), w * scale, (y1 - y0) * scale}, scratch, {0, 0, w, y1 - y0}, false);
    d.read_rect(scratch, {0, 0, w, y1 - y0}, dst, off);
}

// The views of a split screen of `n` (1 .. 4) on a w x h target: 2 one above the other, 3 and 4 in quarters (the test's own
// layout: a game gives its views' rectangles)
inline Rect dl_view(std::uint32_t n, std::uint32_t i, std::uint32_t w, std::uint32_t h) {
    if (n == 1) return {0, 0, w, h};
    if (n == 2) return {0, static_cast<std::int32_t>(i * h / 2), w, h / 2};
    return {static_cast<std::int32_t>((i % 2) * w / 2), static_cast<std::int32_t>((i / 2) * h / 2), w / 2, h / 2};
}

inline int run_dl_checks(Device& d) {
    g_failed = 0;
    constexpr std::uint32_t W = 64, kDraws = 2;
    Buffer* verts = d.make_buffer(BufferKind::Storage, 16 * sizeof(Vertex));
    Buffer* cmds = d.make_buffer(BufferKind::Indirect, kDraws * 16);
    Buffer* rows = d.make_buffer(BufferKind::Staging, 16 * 8 * 4);
    Buffer* rb[5];
    for (Buffer*& r : rb) r = d.make_buffer(BufferKind::Readback, W * W * 4);
    Image* t_ind = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* t_dst = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* t_dst2 = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* dst_copy = d.make_image(ImageKind::Picture, W, W, 1, 1);
    Image* t_copy = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* t_rows = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* scratch = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* t_views = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* depth = d.make_image(ImageKind::Depth, W, W, 1, 1);
    Buffer* rbd = d.make_buffer(BufferKind::Readback, W * W * 4);
    // two triangles side by side (9.): left half red, right half green; then a full-screen blue one (10., 13.)
    const Vertex v[] = {
        {{-1, -1, 0.5f, 1}, {1, 0, 0, 1}, {}}, {{0, -1, 0.5f, 1}, {1, 0, 0, 1}, {}}, {{-1, 1, 0.5f, 1}, {1, 0, 0, 1}, {}},
        {{0, -1, 0.5f, 1}, {0, 1, 0, 1}, {}},  {{1, -1, 0.5f, 1}, {0, 1, 0, 1}, {}}, {{0, 1, 0.5f, 1}, {0, 1, 0, 1}, {}},
        {{-1, -1, 0.5f, 1}, {0, 0, 1, 1}, {}}, {{3, -1, 0.5f, 1}, {0, 0, 1, 1}, {}}, {{-1, 3, 0.5f, 1}, {0, 0, 1, 1}, {}},
    };
    std::memcpy(verts->ptr, v, sizeof v);
    for (std::uint32_t y = 0; y < 8; ++y)  // (12.) 16 x 8 pixels, each its own
        for (std::uint32_t x = 0; x < 16; ++x) {
            const std::uint32_t c = 0xff000000u | (y * 16 + x) * 0x010203u;
            std::memcpy(rows->ptr + (y * 16 + x) * 4, &c, 4);
        }
    const float inline_colours[4][4] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 0, 1}};
    const float black[4] = {0, 0, 0, 1}, red[4] = {1, 0, 0, 1}, one = 1.0f;
    PipeKey k;
    k.vs = 20, k.fs = 30;
    const bool dst_read = d.caps().dst_read;

    d.begin_slot(0);
    {  // 9. the draws written by a dispatch, drawn indirect (Deadlocked's tfrag)
        Bindings b;
        b.buffers[0] = cmds;
        struct {
            std::uint32_t first, n;
        } p{0, kDraws};
        set_push(b, p);
        d.dispatch(11, b, 1, 1, 1);
        d.barrier_compute_to_draw();
        d.begin_rendering(t_ind, nullptr, black, nullptr);
        Bindings bd;
        bd.buffers[0] = verts;
        set_push(bd, FragPush{0, 0, 0});
        check(d.draw_indirect(k, bd, cmds, 0, kDraws), "9. the dispatch's draws drawn indirect");
        d.end_rendering();
    }
    if (dst_read) {  // 10. a draw that reads its target's pixel: red cleared, blue added
        d.begin_rendering(t_dst, nullptr, red, nullptr);
        PipeKey kd = k;
        kd.fs = 31;
        kd.reads_target = 1;
        Bindings b;
        b.buffers[0] = verts;
        check(d.draw(kd, b, 6, 3), "10. the target's pixel read (reads_target)");
        d.end_rendering();
    }
    {  // 10b. the same draw on any device, without dst_read: the target's pixels under the draw (here the whole target, the
       // rectangle at 0, 0) copied to a Picture first, read by the shader as the frame at its own position minus the origin
        d.clear_image(t_dst2, red);
        const CopyRegion r{0, 0, 0, 0, W, W};
        d.copy_regions(t_dst2, dst_copy, &r, 1);
        d.sample(dst_copy);
        d.begin_rendering(t_dst2, nullptr, nullptr, nullptr);
        PipeKey kc = k;
        kc.fs = 32;
        Bindings b;
        b.buffers[0] = verts;
        b.frame = dst_copy;
        struct {
            std::int32_t ox, oy;
        } o{r.dx, r.dy};
        set_push(b, o);
        check(d.draw(kc, b, 6, 3), "10b. the target's pixel from a copy (no dst_read)");
        d.end_rendering();
    }
    {  // 11. clear_image and clear_depth outside a rendering; copy_regions (MrpCopy)
        const float green[4] = {0, 1, 0, 1};
        d.clear_image(t_copy, black);
        d.clear_image(scratch, green);
        d.clear_depth(depth, 0.25f);
        const CopyRegion r{0, 0, 16, 8, 8, 4};
        d.copy_regions(scratch, t_copy, &r, 1);
        d.read_image(depth, rbd, 0);  // (before 13. draws into it)
    }
    {  // 12. Deadlocked's rows at scale 2: up, then back down
        d.clear_image(t_rows, black);
        dl_upload_rows(d, t_rows, scratch, rows, 0, 16, 4, 12, 2);
        dl_read_rows(d, t_rows, scratch, 16, 4, 12, 2, rb[3], 0);
    }
    {  // 13. four views (Deadlocked's four-player split screen): one target, a viewport and a scissor each, a shared depth
        d.begin_rendering(t_views, depth, black, &one);
        PipeKey kv = k;
        kv.depth_test = 1 /* VK_COMPARE_OP_LESS */ + 1;
        kv.depth_write = 1;
        for (std::uint32_t view = 0; view < 4; ++view) {
            const Rect r = dl_view(4, view, W, W);
            d.set_viewport(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h), 0, 1);
            d.set_scissor(r);
            Bindings b;
            b.buffers[0] = verts;
            b.inline_data = inline_colours;
            b.inline_size = sizeof inline_colours;
            set_push(b, FragPush{2, view, 0});
            check(d.draw(kv, b, 6, 3), "13. a view's draw");
        }
        d.end_rendering();
    }
    d.read_image(t_ind, rb[0], 0);
    d.read_image(t_dst, rb[1], 0);
    Buffer* rb10b = d.make_buffer(BufferKind::Readback, W * W * 4);
    d.read_image(t_dst2, rb10b, 0);
    d.read_image(t_copy, rb[2], 0);
    d.read_image(t_views, rb[4], 0);
    d.submit_slot(0);
    d.wait_slot(0);

    const auto* c = reinterpret_cast<const std::uint32_t*>(cmds->ptr);
    check(c[0] == 3 && c[1] == 1 && c[2] == 0 && c[3] == 0 && c[6] == 3, "9. the commands the dispatch wrote");
    check(pixel(rb[0], W, 8, 16) == 0xff0000ffu && pixel(rb[0], W, 40, 16) == 0xff00ff00u, "9. red left, green right (two indirect draws)");
    if (dst_read) check(pixel(rb[1], W, 32, 32) == 0xffff00ffu, "10. red read back and blue added: magenta");
    else std::printf("[gpu-selftest] 10. not run: %s has no dst_read (10b is the fallback)\n", d.tag());
    check(pixel(rb10b, W, 32, 32) == 0xffff00ffu && (!dst_read || pixel(rb10b, W, 32, 32) == pixel(rb[1], W, 32, 32)),
          "10b. the copy's fallback: magenta, as 10.");
    check(pixel(rb[2], W, 16, 8) == 0xff00ff00u && pixel(rb[2], W, 23, 11) == 0xff00ff00u && pixel(rb[2], W, 24, 8) == 0xff000000u &&
              pixel(rb[2], W, 15, 8) == 0xff000000u,
          "11. clear_image, then copy_regions: an 8 x 4 green rectangle at (16, 8)");
    float dz;
    std::memcpy(&dz, rbd->ptr + (5 * W + 5) * 4, 4);
    check(std::fabs(dz - 0.25f) < 1e-6f, "11. clear_depth outside a rendering");
    bool rows_ok = true;
    for (std::uint32_t y = 0; y < 8 && rows_ok; ++y)
        for (std::uint32_t x = 0; x < 16 && rows_ok; ++x) rows_ok = pixel(rb[3], 16, x, y) == pixel(rows, 16, x, y);
    check(rows_ok, "12. 16 x 8 pixels up at scale 2 and back down (upload_rows / read_rows on the facade)");
    bool views_ok = true;
    for (std::uint32_t view = 0; view < 4; ++view) {
        const Rect r = dl_view(4, view, W, W);
        const float* f = inline_colours[view];
        const std::uint32_t want = 0xff000000u | (f[2] > 0 ? 0xff0000u : 0) | (f[1] > 0 ? 0xff00u : 0) | (f[0] > 0 ? 0xffu : 0);
        views_ok = views_ok && pixel(rb[4], W, static_cast<std::uint32_t>(r.x) + 4, static_cast<std::uint32_t>(r.y) + 4) == want &&
                   pixel(rb[4], W, static_cast<std::uint32_t>(r.x) + r.w - 4, static_cast<std::uint32_t>(r.y) + r.h - 4) == want;
    }
    check(views_ok, "13. four views: red, green, blue, yellow quarters");
    std::printf("[gpu-selftest]   indirect %08x %08x | dst %08x | views %08x %08x %08x %08x\n", pixel(rb[0], W, 8, 16), pixel(rb[0], W, 40, 16),
                pixel(rb[1], W, 32, 32), pixel(rb[4], W, 8, 8), pixel(rb[4], W, 40, 8), pixel(rb[4], W, 8, 40), pixel(rb[4], W, 40, 40));
    for (Buffer* x : {verts, cmds, rows, rb[0], rb[1], rb[2], rb[3], rb[4], rbd, rb10b}) d.destroy(x);
    for (Image* x : {t_dst2, dst_copy, t_ind, t_dst, t_copy, t_rows, scratch, t_views, depth}) d.destroy(x);
    return g_failed;
}

}  // namespace gpu_test
