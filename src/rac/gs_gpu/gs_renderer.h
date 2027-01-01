// The GS on the GPU: the replica's primitives drawn by the renderer's device (runtime/gs/gs_backend.h), on the game's
// thread; the window's thread shows the latest picture it published.
#pragma once

#include <rac/gs/gs_raster.h>
#include <rac/gs/gs_replica.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace rac::gs_gpu {

// (rac2's runtime/gs/gs_backend.h, the engine's replica has no backend of its own: its hooks reach the game, which calls these)
// Who draws the GS replica's primitives on the GPU, keeping its frames in its own images. It keeps the local memory and its
// images in step where the game can tell the difference:
//   - an upload into a frame the GPU holds (the game putting a picture back) reaches its image before the next draw;
//   - a read of the local memory (the GS -> EE transfer, a texture read in a format the GPU cannot sample) first gets
//     the GPU's pixels;
//   - the PCRTC shows the GPU's frame.
class Backend {
public:
    virtual ~Backend() = default;
    // A primitive at its kick (on the game's thread, in the GS's order).
    virtual void draw(gs::Gs& gs, const gs::Primitive& p) = 0;
    // A host -> local transfer starts: the rectangle (x, y, w, h) of the buffer at block `bp` (`bw` x 64 pixels wide,
    // format `psm`) is about to be written into the local memory (its data follow, before any later primitive).
    virtual void upload(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                        std::uint32_t h) = 0;
    // The local memory at block `bp` is about to be read by the EE (a local -> host transfer): the frame drawn there,
    // if the GPU holds it, is written into the local memory first.
    virtual void store(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm) = 0;
    // A vsync: the picture the PCRTC shows now (`crtc`) is published to the host's window.
    virtual void vsync(gs::Gs& gs, const gs::Pcrtc& crtc) = 0;
    // As vsync, optionally returning a CPU copy of the visible output in
    // renderer pixels. The caller owns the copy. Empty if unavailable.
    virtual void vsync_capture(gs::Gs& gs, const gs::Pcrtc& crtc, gs::TexImage* out) {
        if (out) *out = {};
        vsync(gs, crtc);
    }
    // (testing) every frame the GPU drew written into the local memory
    virtual void sync_all(gs::Gs& gs) { (void)gs; }
    // (threads: the drawing on its own thread, the GS replica on another) the local memory's lock, held around the
    // backend's reads and writes of the local memory and of the replica's texture decodes; and the count of the backend's
    // writes into the local memory (a decode made before one may be stale: the drawing decodes it again)
    virtual void set_memory_lock(std::mutex* m) { (void)m; }
    virtual std::uint32_t memory_writes() const { return 0; }
    // An upload's data written (after its upload call, before any later primitive): the local memory's `n` bytes from
    // `lo` as it left them (its transfer_bytes). On the drawing's thread the backend keeps them as its own copy of the
    // memory, which it reloads a frame's marked rows from: the replica's memory may hold later transfers' bytes by then.
    virtual void upload_bytes(gs::Gs& gs, std::uint32_t lo, const std::uint8_t* p, std::uint32_t n) { (void)gs, (void)lo, (void)p, (void)n; }
    // Whether a texture in format `tpsm` inside a frame the GPU drew in format `fpsm` (where its layout allows) is read from
    // the frame's image (a T8's CLUT from the local memory), not downloaded and decoded again
    virtual bool frame_texture(std::uint32_t tpsm, std::uint32_t fpsm) const { (void)tpsm, (void)fpsm; return false; }
};

// A picture the GPU holds: `handle` the device's own (GsDevice::picture), `w` x `h` its pixels.
struct GpuPicture {
    const void* handle = nullptr;
    int w = 0, h = 0;
    float v1 = 1.0f;  // (the picture the image's top rows only: their share of its height -- the MRP's target shown as it is)
    // The picture's user: while a copy of this lives, the image is neither destroyed nor drawn into again. A window that samples the
    // image keeps it until the GPU has finished its frame (its fence), not only until the frame is submitted.
    std::shared_ptr<const void> hold;
};

class GsRenderer : public Backend {
public:
    // The latest picture published at a vsync (false: none yet, or the display is off).
    virtual bool picture(GpuPicture& out) = 0;
    // The resolution, n times the GS's (1..5), from any thread: taken at the next vsync (the frames the GPU holds go to the
    // local memory and come back at the new size).
    virtual void set_scale(int n) { (void)n; }
    // The window's picture box in pixels, from any thread (the MRP's frame, RAC2_RENDERER=mrp, is drawn at that size).
    virtual void set_output_size(int w, int h) { (void)w, (void)h; }
    // The 3D's share of that box (Options > Graphics > Render Resolution: rac::settings::render_share, 0.1 .. 2), from any thread: the MRP draws its 3D at the box
    // times it and its 2D at the box (docs/mrp-sky-fx-hud.md, "The 2D")
    virtual void set_render_scale(float pc) { (void)pc; }
    // The MRP's textures (Options > Graphics > Texture Detail), from any thread: true the full ones (every exported mip, the
    // level from the screen), false the GS's (RAC2_MRP_MIP=faithful wins).
    virtual void set_full_textures(bool on) { (void)on; }
    // The MRP's ambient occlusion (Options > Graphics > Ambient Occlusion, docs/mrp-ao.md), from any thread: 0 off, 1 MXAO, 2 MXAO 1/2;
    // its intensity in percent (RAC2_AO / RAC2_AO_INTENSITY win)
    virtual void set_ambient_occlusion(int mode, int intensity) { (void)mode, (void)intensity; }
    // The sun's rays and its shadows over the MRP's 3D (docs/graphics.md), from any thread: 0 off, 1 Low, 2 Medium, 3 High. The game
    // sends its view and sun with a mark (gs_hooks.h's kLookMark); a device without them draws none (RAC2_SUN_RAYS / RAC2_SUN_SHADOWS win)
    virtual void set_sun_rays(int level) { (void)level; }
    virtual void set_sun_shadows(int level) { (void)level; }
};

// (the debug tools' Rendering tab, src/_devtools) the Vulkan GS's counts over its last 60 vsyncs, published at every 60th
// whatever RAC2_GPU_STATS says (which prints them too), and the MRP frame's over its last 300 (RAC2_MRP_STATS prints them).
struct GsStats {
    std::atomic<std::uint64_t> vsync{0}, prims{0}, draws{0}, tex_up{0}, copies{0}, fetches{0}, downloads{0}, textures{0}, targets{0};
    std::atomic<std::uint64_t> fence_us{0}, lock_us{0};
    std::atomic<std::uint64_t> mrp_vsync{0}, mrp_draws{0}, mrp_3d{0}, mrp_eez{0}, mrp_again{0}, mrp_replica{0};
};
extern GsStats g_gs_stats;
// (the debug tools) the textures' detail, live: 0 as the GS has them (TEX1's mip levels and filters), 1 the base level only
// (as RAC2_NO_MIP), 2 the base level, nearest (as RAC2_NEAREST too).
extern std::atomic<int> g_tex_detail;
}  // namespace rac::gs_gpu
