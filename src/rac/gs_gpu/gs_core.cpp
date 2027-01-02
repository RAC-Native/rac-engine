// The GS on the GPU's core (gs_device.h): the replica's primitives drawn into images that stand for the frames of the GS's
// local memory, with the semantics of runtime/gs/gs_raster.cpp (the reference) where the GPU can follow them. The device
// (one per graphics API) records what this decides.
//   - A frame (FRAME's FBP / FBW) is a render target: an RGBA8 image FBW x 64 pixels wide, kRtRows high, times the
//     scale; its rows in use (the drawn ones) give the local memory it covers. A ZBUF base is a D32 image (Z / 2^32).
//   - A texture inside a render target (render to texture, the frame read back by a sprite) is read from a copy of the
//     target's image; any other texture is the replica's decode (Gs::texture_at_kick), uploaded once per decode.
//   - The local memory is kept in step: an upload into a target's memory is drawn into its image before the next use, a
//     read of a target's memory (the GS -> EE transfer, a texture of another format) first downloads the image.
//   - The blend equation: the shader computes the source half (A / B / D's Cs terms, C known: As or FIX), the fixed
//     function the destination half (C from SRC1's alpha, the blend constant or the destination alpha).
// Left out: DATE and C = Ad on non-CT32 frames (C = Ad approximated there), COLCLAMP off, FBMSK bits other than whole bytes, the 16-bit
// formats' precision. Without the target's pixel read (GsCaps::fetch): DATE, C = Ad.
//   - AFAIL's two halves: each drawn for the whole batch, the batch broken where its primitives cover a pixel twice (see cover);
//     a primitive whose alpha (the vertices', the texture's) passes or fails the test throughout is one half only.
#ifdef RAC_TEXTURE_PACKS
#include <rac/texture_packs/packs.h>
#endif
#include <rac/gs_gpu/gs_core.h>
#include <rac/gs_gpu/gs_wide.h>

#include <rac/core/env.h>
#include <rac/facade/gpu_device.h>
#include <rac/gs_gpu/gs_hooks.h>
#include <rac/look/params.h>

#include <rac/gs/gs_raster.h>

// The profiler's zones (rac2's core had one: the wait on a slot's fence) through rac::profiler when the game builds the module with
// it (RAC_KNOB_GS_GPU_PROFILER 1: its zone list must name kDrawFenceWait), else nothing
#if RAC_GS_GPU_PROFILER
#include <rac/profiler/host_profiler.h>
#define RAC_GS_GPU_ZONE(stage) RAC_PROF_ZONE(stage)
#else
#define RAC_GS_GPU_ZONE(stage) ((void)0)
#endif

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>  // (copy_wc's and col_alpha_range's stores and loads; elsewhere their plain loops, the same results)
#define RAC_GS_GPU_SSE2 1
#else
#define RAC_GS_GPU_SSE2 0
#endif

#include <algorithm>
#include <atomic>
#include <bit>
#include <bitset>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>

namespace rac::gs_gpu {

#if RAC_GS_GPU_MRP
namespace {
// (the MRP's records, the game's types: gs::Primitive::record) a type 9 primitive's tie or moby record, a type 10's tfrag record
inline const mrp::TieDraw* tie_of(const gs::Primitive& p) { return p.type == 9 ? static_cast<const mrp::TieDraw*>(p.record.get()) : nullptr; }
inline const mrp::TfragDraw* tfrag_of(const gs::Primitive& p) {
    return p.type == 10 ? static_cast<const mrp::TfragDraw*>(p.record.get()) : nullptr;
}
// (a batch's instance drawn alone, `one` a copy of the batch's primitive) the instance `e`, held by the batch's record
inline void tie_one(gs::Primitive& one, const gs::Primitive& batch, const mrp::TieDraw* e) {
    one.record = std::shared_ptr<const void>(batch.record, e);
    one.n = 1, one.b0 = 0;
}
}  // namespace
#endif

GsStats g_gs_stats;
std::atomic<int> g_tex_detail{0};
namespace {

constexpr float kMrpDepth = 0.125f;              // (the MRP frame's depth: 1 / w times this)
constexpr std::uint64_t kTfragProgram = 0xf42c16b8b9f7e9f8ull;  // (the tfrag program's code: src/game/ports.cpp)
constexpr std::uint64_t kMobyProgram = 0x7cd6461a1108d0efull, kMobyClipProgram = 0x3da36d8b839afe72ull;  // (the moby program's codes)

constexpr int kSlots = kGsSlots;
constexpr std::size_t kPresent = 3;             // the published pictures' ring
constexpr std::size_t kPresentMost = 8;         // (its most, its images in use by the window)
constexpr std::uint32_t kRtRows = 1024;  // a render target's rows (GS pixels)
constexpr std::uint32_t kVram = 4u << 20;  // the local memory's bytes (512 pages of 8 KB)
constexpr std::uint32_t kMrpRows = 512;   // an MRP target's (mrp_target)
constexpr int kMaxScale = 5;            // the resolution's largest multiple (5: 3200 x 2240, 4K's rows covered)
constexpr std::uint64_t kChunk = 4u << 20;
enum : std::uint32_t { CT32 = 0, CT24 = 1, CT16 = 2, CT16S = 0xa, Z32 = 0x30, Z24 = 0x31, Z16 = 0x32, Z16S = 0x3a };

std::uint32_t bits(std::uint64_t v, int lo, int n) { return static_cast<std::uint32_t>((v >> lo) & ((1ull << n) - 1)); }

// (the drawing thread's own costs: RAC2_MRP_DRAW_FAST=0 the code before, testing)
// RAC2_MRP_TIE_TPL_CACHE (1 by default; 0 as before): a template's place in the templates' buffer and its plan's refs kept in the
// template (TieTemplate::draw_base / draw_ref) for the core that found them, not looked up in tie_bases_ / tie_refs_ per primitive
[[maybe_unused]] bool tie_tpl_cache() {
    static const bool on = [] {
        const char* e = std::getenv(RAC_ENV("MRP_TIE_TPL_CACHE"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
bool draw_fast() {
    static const bool on = [] {
        const char* e = std::getenv(RAC_ENV("MRP_DRAW_FAST"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}

// A copy into the GPU's buffers (host-visible, write-combined): non-temporal stores, 16 bytes at a time -- glibc's memcpy takes
// `rep movsb` past a size, slow into write-combined memory (the ties' colours were 20 % of the drawing thread on level 1). The stores
// are ordered before the slot's submit (GsCore::submit_slot's fence)
[[maybe_unused]] void copy_wc(std::uint8_t* dst, const void* src_v, std::size_t n) {
    const auto* src = static_cast<const std::uint8_t*>(src_v);
    if (n < 256 || !draw_fast() || !RAC_GS_GPU_SSE2) {
        std::memcpy(dst, src, n);
        return;
    }
#if RAC_GS_GPU_SSE2
    const std::size_t head = (16 - (reinterpret_cast<std::uintptr_t>(dst) & 15)) & 15;
    std::memcpy(dst, src, head);
    dst += head, src += head, n -= head;
    std::size_t i = 0;
    for (; i + 64 <= n; i += 64) {
        const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i)), b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i + 16));
        const __m128i c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i + 32)), d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i + 48));
        _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i), a);
        _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i + 16), b);
        _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i + 32), c);
        _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i + 48), d);
    }
    for (; i + 16 <= n; i += 16) _mm_stream_si128(reinterpret_cast<__m128i*>(dst + i), _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i)));
    std::memcpy(dst + i, src + i, n - i);
#endif
}

// the least and the largest alpha (the top byte) of n colours: lo | hi << 8
[[maybe_unused]] std::uint32_t col_alpha_range(const std::uint32_t* c, std::size_t n) {
    std::uint32_t lo = 255, hi = 0;
    std::size_t i = 0;
#if RAC_GS_GPU_SSE2
    if (draw_fast() && n >= 8) {  // (16-bit lanes: the alpha in the low half, the high half 0 for the largest, 255 for the least)
        __m128i vlo = _mm_set1_epi16(255), vhi = _mm_setzero_si128();
        const __m128i up = _mm_set1_epi32(0x00ff0000);
        for (; i + 4 <= n; i += 4) {
            const __m128i a = _mm_srli_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(c + i)), 24);
            vhi = _mm_max_epi16(vhi, a);
            vlo = _mm_min_epi16(vlo, _mm_or_si128(a, up));
        }
        alignas(16) std::int16_t l[8], h[8];
        _mm_store_si128(reinterpret_cast<__m128i*>(l), vlo);
        _mm_store_si128(reinterpret_cast<__m128i*>(h), vhi);
        for (int j = 0; j < 8; ++j) lo = std::min(lo, static_cast<std::uint32_t>(l[j])), hi = std::max(hi, static_cast<std::uint32_t>(h[j]));
    }
#endif
    for (; i < n; ++i) lo = std::min(lo, c[i] >> 24), hi = std::max(hi, c[i] >> 24);
    return lo | hi << 8;
}
bool is32(std::uint32_t psm) { return psm == CT32 || psm == CT24 || psm == Z32 || psm == Z24; }
bool is16(std::uint32_t psm) { return psm == CT16 || psm == CT16S || psm == Z16 || psm == Z16S; }
// (the MRP's 2D, GsPush::filter's bits gs_main.glsl reads besides TEX1's) the primitive's glyph cells in its vertices' fog; the crisp
// magnification
constexpr std::uint32_t kCellVertex = 1u << 30, kCrisp = 1u << 31;
// (the MRP's 2D) a glyph cell in a vertex (gs_main.glsl's v_cell): MINU 10 bits, MINV 10, the width - 1 6, the height - 1 6
bool cell_fits(int x0, int x1, int y0, int y1) { return x0 < 1024 && y0 < 1024 && x1 - x0 < 64 && y1 - y0 < 64; }
std::uint32_t cell_pack(int x0, int x1, int y0, int y1) {
    return static_cast<std::uint32_t>(x0) | static_cast<std::uint32_t>(y0) << 10 | static_cast<std::uint32_t>(x1 - x0) << 20 |
           static_cast<std::uint32_t>(y1 - y0) << 26;
}

// A frame of the local memory held by the GPU
struct Rt {
    std::uint32_t fbp = 0;  // block
    std::uint32_t fbw = 0;  // x 64 pixels
    std::uint32_t psm = 0;
    std::uint32_t rows = 0;  // in use (a whole number of pages)
    std::uint32_t mx = 0;    // (the widened view, GsDeviceExtras::widen) the image's margin each side, GS pixels: the frame's column x is the image's mx + x
    GsImage* color = nullptr;
    GsImage* copy = nullptr;
    GsImage* snap = nullptr;  // renderer pixels retained across a store and matching upload
    std::vector<std::uint8_t> snap_bytes;  // corresponding GS bytes starting at lo()
    bool ui_source = false;  // a 2D intermediate copied onto the display
    float sx = 0, sy = 0;  // (an MRP target: its own scale, image pixels to a GS pixel; 0 the replica's, scale_)
    bool copy_valid = false;  // `copy` holds what `color` does, but in the `dirty` rectangles
    std::vector<std::array<int, 4>> dirty;  // drawn since the copy: x0, y0, x1, y1 (GS pixels, exclusive ends)
    void add_dirty(int x0, int y0, int x1, int y1) {
        if (!copy_valid) return;
        for (auto& d : dirty) {
            if (x0 >= d[0] && y0 >= d[1] && x1 <= d[2] && y1 <= d[3]) return;  // inside one already
            // (a neighbour of the same height / width: one rectangle -- the strips of a full-screen pass)
            if (y0 == d[1] && y1 == d[3] && x0 <= d[2] && x1 >= d[0]) { d[0] = std::min(d[0], x0); d[2] = std::max(d[2], x1); return; }
            if (x0 == d[0] && x1 == d[2] && y0 <= d[3] && y1 >= d[1]) { d[1] = std::min(d[1], y0); d[3] = std::max(d[3], y1); return; }
        }
        if (dirty.size() >= 32) {  // too many: their bounding box
            std::array<int, 4> b = {x0, y0, x1, y1};
            for (auto& d : dirty) b = {std::min(b[0], d[0]), std::min(b[1], d[1]), std::max(b[2], d[2]), std::max(b[3], d[3])};
            dirty.assign(1, b);
            return;
        }
        dirty.push_back({x0, y0, x1, y1});
    }
    bool dirty_in(int x0, int y0, int x1, int y1) const {
        for (const auto& d : dirty)
            if (x0 < d[2] && x1 > d[0] && y0 < d[3] && y1 > d[1]) return true;
        return false;
    }
    bool gpu_dirty = false;   // drawn since the local memory last got its pixels
    std::uint32_t gd_lo = 0, gd_hi = 0;  // the rows drawn since then (gpu_dirty: gd_hi > gd_lo)
    std::uint32_t pend_lo = 0, pend_hi = 0;  // rows whose pixels the local memory holds newer (an upload)
    // the local memory's pages (8 KB, by address / 8192) whose bytes are current only in the image: a draw sets its pages, a reload of
    // rows from the memory (apply_pending) or a download clears theirs (extras: what a ghost keeps, GsCore::Ghost)
    std::bitset<512> gpu_pages;
    void pages_drawn(int x0, int y0, int x1, int y1) {  // (GS pixels, exclusive ends)
        const std::uint32_t w = std::max(1u, fbw), pr = page_rows();
        x0 = std::max(x0, 0), y0 = std::max(y0, 0);
        x1 = std::min(x1, static_cast<int>(w * 64)), y1 = std::min(y1, static_cast<int>(rows));
        if (x1 <= x0 || y1 <= y0) return;
        for (std::uint32_t r = static_cast<std::uint32_t>(y0) / pr; r <= static_cast<std::uint32_t>(y1 - 1) / pr; ++r)
            for (std::uint32_t c = static_cast<std::uint32_t>(x0) / 64; c <= static_cast<std::uint32_t>(x1 - 1) / 64; ++c)
                if (const std::uint32_t a = (lo() + (r * w + c) * 8192) / 8192; a < 512) gpu_pages.set(a);
    }
    void pages_current(std::uint32_t y0, std::uint32_t y1) {  // (rows the memory holds as the image does)
        const std::uint32_t w = std::max(1u, fbw), pr = page_rows();
        for (std::uint32_t r = y0 / pr; r < (y1 + pr - 1) / pr; ++r)
            for (std::uint32_t c = 0; c < w; ++c)
                if (const std::uint32_t a = (lo() + (r * w + c) * 8192) / 8192; a < 512) gpu_pages.reset(a);
    }
    // (the destination alpha's top bit, for DATE: a rectangle every pixel of which a sprite wrote an alpha below 128 -- the game's
    // full-screen pass that writes its 3D's alpha --, and the box of the alpha written since that may not be; GS pixels, exclusive ends,
    // empty when x1 <= x0; and inside it the rectangles of the alpha written since that may not be. A DATE draw passing on the top bit
    // 1 inside `a_low` passes only inside `a_high`)
    std::array<int, 4> a_low{};
    std::vector<std::array<int, 4>> a_high;
    void a_forget() {
        a_low = {};
        a_high.clear();
    }
    std::uint32_t page_rows() const { return is16(psm) ? 64 : 32; }
    std::uint32_t lo() const { return fbp * 256; }
    std::uint32_t hi() const { return fbp * 256 + rows / page_rows() * std::max(1u, fbw) * 8192; }
};

struct TexEntry {
    GsImage* img = nullptr;
    std::uint64_t last = 0;  // the serial of the last submission that used it
    bool dead = false;       // replaced by a newer decode: freed once the GPU is done with it
};

class GsCore final : public GsRenderer {
public:
    explicit GsCore(std::unique_ptr<GsDevice> dev) : dev_(std::move(dev)) {}
    GsCore(std::unique_ptr<GsDevice> dev, GsDeviceExtras* ex) : dev_(std::move(dev)), ex_(ex) {}
    ~GsCore() override;
    bool init(std::string& error);

    void draw(gs::Gs& gs, const gs::Primitive& p) override;
    void upload(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                std::uint32_t h) override;
    void store(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm) override;
    void sync_all(gs::Gs& gs) override {
        settle(gs, 0, kVram);
        for (auto& rt : rts_)
            if (rt->gpu_dirty) download(gs, *rt);
    }
    void vsync(gs::Gs& gs, const gs::Pcrtc& crtc) override { vsync_capture(gs, crtc, nullptr); }
    void vsync_capture(gs::Gs& gs, const gs::Pcrtc& crtc, gs::TexImage* capture) override;
    bool picture(GpuPicture& out) override;
    // (with the MRP's 2D at the window's resolution the GS's own targets take their scale from the window: mrp_rt_scale, not this)
    void set_scale(int n) override {
        if (!(mrp_ && mrp_2d_rac1_)) want_scale_.store(std::clamp(n, 1, kMaxScale));
    }
    void set_full_textures(bool on) override { mrp_full_tex_.store(on, std::memory_order_relaxed); }
    void set_ambient_occlusion(int mode, int intensity) override {
        ao_mode_.store(std::clamp(mode, 0, 6), std::memory_order_relaxed);
        ao_intensity_.store(std::clamp(intensity, 0, 200), std::memory_order_relaxed);
    }
    void set_sun_rays(int level) override { rays_.store(std::clamp(level, 0, look::kRaysSteps), std::memory_order_relaxed); }
    void set_sun_shadows(int level) override { shadows_.store(std::clamp(level, 0, 3), std::memory_order_relaxed); }
    void set_output_size(int w, int h) override {
        if (w > 0 && h > 0) want_out_.store(static_cast<std::uint32_t>(std::min(w, 8192)) | static_cast<std::uint32_t>(std::min(h, 8192)) << 16);
    }
    void set_render_scale(float pc) override {
        want_pc_.store(static_cast<std::uint32_t>(std::lround(std::clamp(pc, 0.25f, 2.0f) * 100.0f)));
    }
    void set_memory_lock(std::mutex* m) override { mem_mu_ = m; }
    std::uint32_t memory_writes() const override { return mem_writes_.load(std::memory_order_acquire); }
    void upload_bytes(gs::Gs&, std::uint32_t lo, const std::uint8_t* p, std::uint32_t n) override {
        if (lo < mem_.size() && n != 0) std::memcpy(mem_.data() + lo, p, std::min<std::size_t>(n, mem_.size() - lo));
    }
    // (draw's paths for a texture from a target: the same layout, 32 or 16 bits; a T8 inside a 32-bit or CT16 frame)
    bool frame_texture(std::uint32_t tpsm, std::uint32_t fpsm) const override {
        if ((tpsm == CT32 || tpsm == CT24) && (fpsm == CT32 || fpsm == CT24)) return true;
        if (tpsm == CT16 || tpsm == CT16S) return tpsm == fpsm && !no_rt16_;
        return tpsm == 0x13 && pal_ok_ && (fpsm == CT32 || fpsm == CT24 || (fpsm == CT16 && !no_rt16_));
    }

private:
    struct Slot {
        bool submitted = false;
        std::uint64_t serial = 0;
        std::vector<GsBuffer*> verts, stage;
        std::size_t vi = 0, si = 0;
        std::uint64_t voff = 0, soff = 0;
        std::vector<GsBuffer*> idx;  // (RAC2_MRP_TIE_INDEXED: the indexed batches' indices, 32 bits each)
        std::size_t ii = 0;
        std::uint64_t ioff = 0;
        std::vector<GsImage*> trash;
        // (the MRP's ties) the instances' records drawn from this slot (tie.vert's), the last written; (testing) the check buffer
        // and the vertices expected there
        GsBuffer* tie_inst = nullptr;
        GsBuffer* tie_chk = nullptr;
        std::uint64_t tie_off = 0;
        std::uint64_t tie_serial = 0;
        std::uint32_t tie_index = 0;
        std::vector<gs::Vertex> tie_expect;
        // (the MRP's native mobys) the mobys' poses written into tie_inst (by the moby's serial), the normal table's
        std::unordered_map<std::uint64_t, std::uint32_t> moby_skins;
        const void* moby_normals = nullptr;
        std::uint32_t moby_normals_at = 0;
    };
    struct Present {
        GsImage* img = nullptr;
        std::shared_ptr<const void> hold;  // GpuPicture::hold of the image, once published
        // (only this holder has it: a user lets go from its thread after its fence, and takes one under pic_m_ from latest_ alone)
        bool used() const { return hold != nullptr && hold.use_count() > 1; }
    };
    // A picture's image no longer wanted (another size): destroyed when its users have let go and the slots are done with it
    struct OldPicture {
        GsImage* img;
        std::shared_ptr<const void> hold;
        std::uint64_t serial;
    };

    void destroy_image(GsImage*& im) {
        if (im != nullptr) dev_->destroy(im);
        im = nullptr;
    }
    void destroy_buffer(GsBuffer*& b) {
        if (b != nullptr) dev_->destroy(b);
        b = nullptr;
    }
    void trash(GsImage*& im);
    void trash_picture(Present& p);
    void free_old_pictures();
    Present* free_holder(std::vector<Present*>& ring, std::size_t& next);

    void begin_slot();
    void submit_slot();
    void flush_wait();
    // What the GPU is done with given back, for an allocation that failed: a limit reached costs time, not the picture. `flush`: the
    // current slot's commands done first (only where no texture was looked up for a primitive not drawn yet, nor a CLUT)
    void make_room(bool flush);
    // `color` and `copy` for a target of w x h, room made when there is none; false: neither (said once in a while)
    bool make_pair(gs::Gs& gs, std::uint32_t w, std::uint32_t h, GsImage*& color, GsImage*& copy);
    GsBuffer* chunk(GsBufferKind kind, std::uint64_t size);  // (a slot's: room made for it once)
    std::uint64_t room_failed_ = ~0ull;  // the vsync at which making room was not enough: not tried again before the next
    std::uint64_t room_made_ = 0, targets_failed_ = 0;
    // `bytes` of staging memory in the current slot (its buffer and offset)
    std::uint8_t* stage(std::uint64_t bytes, GsBuffer*& buf, std::uint64_t& off);

    Rt* rt_at(std::uint32_t addr);
    bool t8_inside(const Rt& rt, std::uint32_t tbp, std::uint32_t tbw, int tw, int th) const;
    bool tex_drawn(gs::Gs& gs, Rt& rt, std::uint32_t tbp, std::uint32_t tbw, std::uint32_t tpsm, int tw, int th);
    Rt* target(gs::Gs& gs, std::uint32_t fbp, std::uint32_t fbw, std::uint32_t psm, std::uint32_t rows);
    void drop_rt(gs::Gs& gs, std::size_t i, bool ghost = false);
    // (extras, docs/gs.md 6.1) a CT32 target another one took the memory of, its pixels kept on the GPU: `pages`, those of its pages
    // whose bytes are current only in its image (Rt::gpu_pages). The blur's and the distortion's buffers take each other's memory
    // twice a frame, each drawn whole before it is read: the next target over them takes their pages image to image (take_ghosts),
    // an upload over a whole page makes it the memory's, and a read of the memory itself waits for them (settle).
    // RAC_ENV("GPU_GHOSTS")=0: downloaded when replaced, as without extras.
    struct Ghost {
        std::unique_ptr<Rt> rt;
        std::bitset<512> pages;
    };
    std::vector<Ghost> ghosts_;
    const char* settle_why_ = "";  // (RAC_ENV("GHOST_TRACE")=n: the first n read-backs said, with this)
    bool ghosts_on() const;
    void take_ghosts(gs::Gs& gs, Rt& rt, std::uint32_t lo, std::uint32_t hi);
    bool settle(gs::Gs& gs, std::uint32_t lo, std::uint32_t hi);
    void settle_pages(gs::Gs& gs, Ghost& g);
    void drop_ghosts_empty();
    void upload_ghosts(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                       std::uint32_t h);
    Rt* rewiden(gs::Gs& gs, std::size_t i, std::uint32_t fbw);
    GsImage* depth_for(std::uint32_t zbp, std::uint32_t w, std::uint32_t h);
    void apply_pending(gs::Gs& gs, Rt& rt);
    void refresh_copy(gs::Gs& gs, Rt& rt, int x0, int y0, int x1, int y1);
    // (the MRP's in-place pass drawn into the target's copy image: sprites of one state reading their target a texel a pixel across
    // and writing every pixel they cover whatever was there -- the game's copy of its 3D onto itself, 416 rows onto 415. The target
    // and its copy swap images at the pass's first sprite: the sprites read the target as it was, as the copy made for them did, and
    // draw into the other image; at its end the pixels they did not cover are copied in. The whole target's copy, 0.6 ms a vsync at
    // 5120 x 1440, becomes its uncovered border's. RAC2_MRP_SELF_PASS=0: the copy, as before)
    Rt* pp_rt_ = nullptr;
    gs::DrawState pp_st_{};
    std::vector<GsRect> pp_cov_;  // (the target's pixels the pass's sprites covered)
    void pp_end();
    void download(gs::Gs& gs, Rt& rt, std::uint32_t y0 = 0, std::uint32_t y1 = 0xffffffffu);  // rows [y0, y1): whole pages
    GsImage* texture(const gs::TexImage& t);
    // (`base`: the level 0 when not p.tex -- extras: a base decoded again from a target's rows)
    GsImage* mip_atlas(const gs::Primitive& p, std::uint32_t& w, std::uint32_t& h, const gs::TexImage* base = nullptr);
    // (the MRP's full textures, runtime/mrp/texture_assets.h) the exported texture whose mip `mip` the decode `t` is: its
    // levels in one image (mip_atlas's layout), level 0's size, the levels after the first; nullptr: none
    // (`cls`: the world drawn natively, the group's class's texture, world_assets.h -- in place of the one found by the decode's content)
#if RAC_GS_GPU_MRP
    GsImage* mrp_full_texture(const gs::TexImage& t, std::uint32_t& w0, std::uint32_t& h0, std::uint32_t& more, int& mip,
                              const formats::Texture* cls = nullptr, std::uint64_t cls_id = 0);
#endif
    std::uint64_t st_cls_tex_[4] = {}, st_cls_kind_[2][3] = {};  // (RAC2_MRP_STATS: world groups' textures: the class's, the class's not the decode's size, checked same, checked different; st_cls_kind_: ties / shrubs: given, not of its sizes, different)
    struct MrpTexHit {
        const mrp::Texture* tex = nullptr;  // (nullptr: the decode is no exported texture)
        std::uint64_t id = 0;
        int mip = 0;
        int first = 0;  // (the first level drawn: 0, or the decode's own when the levels above it do not look like it)
    };
    std::unordered_map<std::uint64_t, MrpTexHit> mrp_tex_hits_;  // a decode's id -> its texture
    std::uint64_t st_mrp_full_ = 0, st_mrp_gs_tex_ = 0;
    bool mrp_assets_ = false;                // (the full textures' index: the assets there)
    std::atomic<bool> mrp_full_tex_{true};  // (Texture Detail; RAC2_MRP_MIP=faithful: the GS's textures and mip choice)
    struct ProgStat {
        std::uint64_t prims = 0, zte = 0, zwrite = 0, verts = 0;
        double ratio = 0;  // (the sum of Q over the Q its Z gives)
        std::uint64_t sprites = 0;
        double log_aspect = 0;  // (the sprites' width over height in the target's pixels, logs summed)
    };
    std::map<std::uint64_t, ProgStat> prog_stats_;  // (RAC2_MRP_PROGS)
    std::uint64_t st_tie_cpu_why_[2][4] = {};  // (RAC2_MRP_STATS: groups of type 9 made on the CPU, [0] the world's (ties, shrubs), [1] the moby chunks': a texture from a target or no room, AFAIL, reads, no record room)
    GsImage* new_texture(std::uint64_t key, std::uint32_t w, std::uint32_t h, const std::uint32_t* px);

    void set_target(Rt* rt, GsImage* depth);
    void ensure_rendering();
    void end_rendering();
    void flush_batch();
    bool cover(int type, const gs::Vertex* pv, std::size_t nv, int cx0, int cy0, int cx1, int cy1, int zmode, bool mark);
    void draw_split(gs::Gs& gs, const gs::Primitive& p);
    // (testing, RAC2_RACE_CHECK) a target's rows / a texture's bytes (and CLUT) handed to gs::g_race_check
    static void race_rows(const Rt& rt, std::uint32_t y0, std::uint32_t y1, bool write, const char* what) {
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        hooks().race_check(rt.lo() + y0 / pr * row_bytes, rt.lo() + (y1 + pr - 1) / pr * row_bytes, write, what);
    }
    static void race_tex(std::uint64_t tex0, const char* what) {
        const std::uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), tpsm = bits(tex0, 20, 6);
        const std::uint32_t tw = 1u << std::min(10u, bits(tex0, 26, 4)), th = 1u << std::min(10u, bits(tex0, 30, 4));
        const std::uint32_t bpp8 = tpsm <= 0x01 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c ? 8 : tpsm == 0x13 ? 2 : tpsm == 0x14 ? 1 : 4;
        const std::uint32_t lo = tbp * 256;
        hooks().race_check(lo, lo + std::max(tbw * 64, tw) * th * bpp8 / 2 + 8192, false, what);
        if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)
            hooks().race_check(bits(tex0, 37, 14) * 256, bits(tex0, 37, 14) * 256 + 1024, false, "redecode clut");
    }
    // (the MRP's ties) a primitive of type 9 drawn from its triangles made here; the template's vertices in tie_tpl_ (its first
    // quadword, UINT32_MAX: no room); the instance's record in the slot's buffer (UINT32_MAX: no room)
#if RAC_GS_GPU_MRP
    void draw_tie_cpu(gs::Gs& gs, const gs::Primitive& p);
#endif
    void draw_inner(gs::Gs& gs, const gs::Primitive& p);
#if RAC_GS_GPU_MRP
    // (the MRP's tfrags, vk_tfrag.h) a primitive of type 10 drawn from its triangles made here (the CPU's reference)
    void draw_tfrag_cpu(gs::Gs& gs, const gs::Primitive& p);
    std::uint32_t tie_base(const mrp::TieTemplate& t);
    std::uint32_t tie_record(const mrp::TieDraw& d, std::uint32_t base);
    void tie_check(Slot& s);
#endif
    // (the MRP's frame, docs/mrp-frame.md; RAC2_RENDERER=mrp) per frame buffer the display shows, its target: the frame's
    // primitives (the 3D with its own depth, 1 / w, D32F; the 2D over it), the picture at the vsync that shows it
    struct MrpTarget {
        std::unique_ptr<Rt> rt;
        GsImage* depth = nullptr;
        bool shown = true;  // (shown since its last clear: the next draw clears it)
        // (present_view: its image published, shared with the picture until its next draw, which takes this one -- the game may read
        // the picture back before it draws again; an upload takes it with the picture copied in)
        GsImage* spare = nullptr;
        bool drawn = false;
        // (the game's copy of this buffer onto another MRP target stretches it down by 1 / ky -- the 3D drawn on 416 rows and
        // copied onto the display's 448 --: drawn ky times taller, so that the copy is pixel for pixel)
        float ky = 1.0f;
        // (the ambient occlusion, docs/mrp-ao.md: its 3D drawn since it was last applied; the projection's centre, in GS pixels, as
        // its 3D's XYOFFSET puts it)
        bool ao_due = false;
        bool ao_done = false;  // (applied this vsync: once -- the game reads its 3D more than once, its 3D drawn on in between)
        float ao_cx = 256.0f, ao_cy = 224.0f;
        bool look_due = false;  // (the sun's rays: owed to its 3D by the frame's mark, look_mark)
        LookView look;
    };
    // (the ambient occlusion: set_ambient_occlusion's; applied over a target's 3D once it is done -- before the first primitive
    // drawn into it that is not the 3D's, before it is read, before it is shown)
    std::atomic<int> ao_mode_{0}, ao_intensity_{75};
    void mrp_ao(MrpTarget& t);
    void mrp_ao_owed(MrpTarget& t, const gs::DrawState& s);
    // (the look on a target whose 3D is over: its occlusion, then the sun's rays)
    void mrp_look(MrpTarget& t) {
        if (t.ao_due) mrp_ao(t);
        if (t.look_due) mrp_rays(t);
    }
    // (the sun's rays and shadows, docs/graphics.md: set_sun_rays's, set_sun_shadows's; the frame's view and sun by its mark)
    std::atomic<int> rays_{0}, shadows_{0};
    int rays_level() const {
        static const int env = std::getenv(RAC_ENV("SUN_RAYS")) != nullptr ? std::clamp(std::atoi(std::getenv(RAC_ENV("SUN_RAYS"))), 0, 3) : -1;
        return !caps_.rays ? 0 : env >= 0 ? env : rays_.load(std::memory_order_relaxed);
    }
    int shadows_level() const {
        static const int env = std::getenv(RAC_ENV("SUN_SHADOWS")) != nullptr ? std::clamp(std::atoi(std::getenv(RAC_ENV("SUN_SHADOWS"))), 0, 3) : -1;
        return !caps_.shadows ? 0 : env >= 0 ? env : shadows_.load(std::memory_order_relaxed);
    }
    look::CascadeFit sun_fit_;
    std::uint64_t look_marked_ = 0;  // (the vsync of the last mark: without one the casters noted are dropped)
    float mrp_sky_d_ = 1e-7f;        // (the depth the sky was last drawn at)
    void look_mark(const gs::Primitive& p);
    bool look_region(const MrpTarget& t, const LookView& v, GsLookView& out);
    void mrp_shadows(MrpTarget& t, const LookView& v);
    void mrp_rays(MrpTarget& t);
    void draw_scene(gs::Gs& gs, const gs::Primitive& p);
    // (the MRP's 2D: an in-place pass -- a frame read and written back by sprites in strips -- reads the frame as it was when
    // the pass began, not as its strips have left it: the last such pass's state and target, 0 / null after any other draw)
    std::uint64_t mrp_pass_key_ = 0;
    const Rt* mrp_pass_rt_ = nullptr;
    bool mrp_pass_kept_ = false;  // (the last draw was such a strip)
    // (RAC2_RENDERER=mrp, on a device that draws it: caps().mrp)
    bool mrp_ = [] {
        const char* r = std::getenv(RAC_ENV("RENDERER"));
        return r != nullptr && std::string(r) == "mrp";
    }();
    std::unordered_map<std::uint32_t, MrpTarget> mrp_targets_;
    std::uint64_t st_mrp_draws_ = 0, st_mrp_3d_ = 0, st_mrp_eez_ = 0;
    std::set<std::uint32_t> mrp_shown_fbps_;  // (the frame buffers the display showed: their primitives are the MRP's)
    std::set<std::uint32_t> mrp_3d_fbps_;     // (and those the 3D draws into: the game's own back buffers)
    // (the MRP's frame) a texture read from a target the MRP draws instead: its MRP target (the game's copies of its 3D)
    Rt* mrp_source(Rt* src) {
        if (!mrp_ || src == nullptr) return src;
        auto it = mrp_targets_.find(src->fbp);
        return it != mrp_targets_.end() && it->second.rt != nullptr && it->second.drawn ? it->second.rt.get() : src;
    }
    float mrp_num_ = 1.0f;                     // (the last moby record's Q numerator: the clipped mobys' depth)
    // (the EE's 3D: its GS Z to the MRP's depth -- Z = a + b q over a frame's VU primitives, q = 1 / w; the last frame's fit)
    double mrp_fit_[5] = {};  // n, the sums of q, z, q q, q z
    double mrp_za_ = -480.0, mrp_zb_ = 16777216.0;
    bool mrp_zfit_ = true;
    Rt* mrp_target(const Rt& like, bool keep = false);
    // (the MRP's frame at the window's resolution) set_output_size's box (w | h << 16; 0 none: the replica's scale); the
    // targets' scale now (0 none yet), and since which vsync the box or the display's size asked for another
    std::atomic<std::uint32_t> want_out_{0};
    std::atomic<std::uint32_t> want_pc_{100};  // (set_render_scale, percent)
    float mrp_sx_ = 0, mrp_sy_ = 0;  // (the window's: the 2D's)
    float mrp_pc_ = 1.0f;            // (the 3D's share: its targets at mrp_sx_ times it)
    // RAC2_MRP_2D=native (the default with the MRP): a target the 3D is drawn into at the 3D's scale, the others -- the shown buffer:
    // the 3D's copy and the 2D -- at the window's; replica (or 0): every target at the 3D's (the 2D at the Render Resolution)
    const bool mrp_2d_native_ = [] {
        const char* e = std::getenv(RAC_ENV("MRP_2D"));
        return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0");
    }();
    // (the MRP's 2D drawn as rac1-native's mrp_2d: the GS's own targets at the window's scale, the glyphs in their cells -- with the
    // MRP's reader, mrp/chain_2d.h; RAC2_MRP_CHAIN=replica as before)
    const bool mrp_2d_rac1_ = mrp_2d_native_ && mrp::chain_2d_mode() != 0;
    // An explicit replica scale keeps the old intermediate for comparisons.
    const bool native_ui_ = mrp_2d_rac1_ && std::getenv(RAC_ENV("MRP_RT_SCALE")) == nullptr;
    bool ui_seen_ = false;  // (a UI pass started once, Hooks::starts_ui_pass: until then a game draws exactly as before the hook)
    std::uint64_t mrp_out_ = 0, mrp_out_new_ = 0;  // (the box | the display's size << 32 that the scale follows; the last one seen)
    std::uint64_t mrp_out_since_ = 0;
    // (the MRP's last picture, its frame buffer and size: shown again while that buffer is, undrawn since)
    Present* mrp_last_ = nullptr;
    std::uint32_t mrp_last_fbp_ = 0, mrp_last_w_ = 0, mrp_last_h_ = 0;
    std::uint64_t st_mrp_again_ = 0, st_mrp_replica_ = 0;
    // (the MRP's full textures and its mip from the screen: Texture Detail, unless RAC2_MRP_MIP=faithful)
    bool mrp_full() const {
        static const bool faithful = std::getenv(RAC_ENV("MRP_MIP")) != nullptr && std::strcmp(std::getenv(RAC_ENV("MRP_MIP")), "faithful") == 0;
        return !faithful && mrp_full_tex_.load(std::memory_order_relaxed);
    }
    float rt_sx(const Rt& r) const { return r.sx > 0 ? r.sx : static_cast<float>(scale_); }
    float rt_sy(const Rt& r) const { return r.sy > 0 ? r.sy : static_cast<float>(scale_); }
    bool tie_gpu_ = false;
    const bool tie_verify_ = std::getenv(RAC_ENV("MRP_TIE_VERIFY")) != nullptr;  // (testing: the shader's vertices against the CPU's)
    GsBuffer* tie_tpl_ = nullptr;
    std::uint64_t tie_tpl_off_ = 0;
    std::unordered_map<const void*, std::uint32_t> tie_bases_;
    // (tie_tpl_ holds every template drawn since it was last emptied -- they are never freed, the levels' all add up --: once full, a
    // template not in it was drawn on the CPU for the rest of the session -- level 4 at LOD 100 filled it in 900 vsyncs, its ties then
    // the drawing thread's spikes. Now a slot that found it full empties it at the next slot's start, the GPU idle, at most once
    // in kTieTplEvery slots: a view whose templates do not fit still draws the rest on the CPU)
    bool tie_tpl_full_ = false;
    // (testing: RAC2_MRP_TIE_TPL_MB its size, 64 MB by default; RAC2_MRP_TIE_TPL_EMPTY=0 never emptied, as before)
    static std::uint64_t tie_tpl_bytes() {
        const char* e = std::getenv(RAC_ENV("MRP_TIE_TPL_MB"));
        return static_cast<std::uint64_t>(e != nullptr && std::atoi(e) > 0 ? std::atoi(e) : 64) << 20;
    }
    const bool tie_tpl_empty_on_ = [] {
        const char* e = std::getenv(RAC_ENV("MRP_TIE_TPL_EMPTY"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    std::uint64_t tie_tpl_emptied_ = 0, st_tie_tpl_empties_ = 0;
    std::uint64_t tie_tpl_gen_ = 1;  // (tie_bases_'s: one more each time it is emptied -- TieTemplate::draw_base_gen)
    // (this core in TieTemplate::draw_ref_core / draw_base_core: a number of its own, not its address -- a core made later at the same
    // address must not find the earlier one's. Counted from its counter's address, not from 1: the game's own core, in the same
    // process, counts its own from 1 and fills the same templates' fields -- G4.3's two cores must not take each other's)
    const void* const core_id_ = [] {
        static std::atomic<std::uintptr_t> next{0};
        return reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(&next) + 1 + next.fetch_add(1));
    }();
    static constexpr std::uint64_t kTieTplEvery = 120;
    struct TieGroupRef {
        std::uint32_t first = 0, n = 0;  // (first in vref, n triangles)
        std::uint32_t ufirst[2] = {}, un[2] = {};  // (RAC2_MRP_TIE_INDEXED: its refs once each, in uref; their indices from `first` in uidx)
    };
    struct TiePlanRef {
        std::vector<TieGroupRef> groups;
        std::vector<std::uint32_t> vref[2];  // (0 gouraud, 1 flat: vertex | colour vertex << 16)
        std::vector<std::uint32_t> uref[2], uidx[2];  // (each group's distinct refs, first seen first; per triangle vertex its ref's place)
        // (RAC2_MRP_TIE_INST) uref and uidx in tie_iref_ / tie_iidx_ (their first word) while inst_gen is tie_inst_gen_
        mutable std::uint64_t inst_gen = 0;
        mutable std::uint32_t inst_ref[2] = {}, inst_idx[2] = {};
    };
    // (RAC2_MRP_TIE_INST: the world's batch primitives drawn instanced -- their instances' records one word each in the slot's vertex
    // chunk, the template group's refs and indices once in these two, kept across slots and emptied as tie_tpl_ is)
    GsBuffer* tie_iref_ = nullptr;
    GsBuffer* tie_iidx_ = nullptr;
    std::uint64_t tie_iref_off_ = 0, tie_iidx_off_ = 0, tie_inst_gen_ = 1, tie_inst_emptied_ = 0;
    bool tie_inst_full_ = false, tie_inst_failed_ = false;
    [[maybe_unused]] static constexpr std::uint64_t kTieIrefBytes = 8u << 20, kTieIidxBytes = 16u << 20;
    bool tie_inst() const;
#if RAC_GS_GPU_MRP
    bool tie_inst_place(const TiePlanRef& pr);
#endif
    std::uint32_t* inst_words(std::uint32_t n, GsBuffer*& buf, std::uint32_t& first);
    void record_instanced(const GsDrawKey& k, const GsBuffer* inst, std::uint32_t first, std::uint32_t count, std::int32_t vbase, std::uint32_t first_inst,
                          std::uint32_t ninst);
    std::unordered_map<const void*, TiePlanRef> tie_refs_;
#if RAC_GS_GPU_MRP
    const TiePlanRef& tie_plan_ref(const mrp::TieTemplate& t);
#endif
    std::uint64_t st_tie_why_[4] = {};  // (the type 9 primitives made triangles here: texture from a target, no room, cover, no record)
    std::uint64_t st_tie_cov_ = 0;  // (of those by tie.vert: with the coverage)
    std::uint64_t st_tie_gpu_ = 0, st_tie_cpu_ = 0, st_tie_checked_ = 0, st_tie_bad_ = 0;
    std::uint64_t st_tie_batches_ = 0, st_tie_batched_ = 0, st_tie_single_ = 0, st_tie_draws_ = 0;  // (RAC2_MRP_TIE_STATS: the world's batch primitives, their instances; one-instance ones; the indexed and instanced draws)
    std::uint64_t st_moby_native_ = 0;  // (the MRP's native mobys: chunks drawn so)
    std::uint64_t st_moby_cpu_checked_ = 0, st_moby_cpu_bad_ = 0;  // (RAC2_MRP_TIE_VERIFY: their vertices made on the CPU, checked)
    gs::Primitive one_;  // (draw_split: one triangle of a run)
    // (the last check's row spans, when it found no pixel covered: the mark that follows it in draw takes them)
    struct CovSpan {
        int y, xs, xe;
        double zr, zx;
    };
    std::vector<CovSpan> cov_spans_;
    bool cov_spans_ok_ = false;
    int cov_spans_y0_ = 0, cov_spans_y1_ = -1;
    std::uint32_t alpha_range(const gs::TexImage& t);
    void record(const GsDrawKey& k, const GsBuffer* buf, std::uint32_t first, std::uint32_t count);
    GsVertex* add(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t n) { return static_cast<GsVertex*>(add_units(k1, k2, n, sizeof(GsVertex))); }
    // n vertices of `unit` bytes each (a GsVertex, or a tie's reference: tie_unit())
    void* add_units(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t n, std::uint32_t unit);
    // (RAC2_MRP_TIE_INDEXED) nv tie references (8 bytes each) and ni indices into them: the references' place, `idx` the indices',
    // `vbase` the first reference's index in its buffer; null: no room
    void* add_units_indexed(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t nv, std::uint32_t ni, std::uint32_t*& idx, std::uint32_t& vbase);
    bool tie_indexed() const;
    void record_indexed(const GsDrawKey& k, const GsBuffer* vb, const GsBuffer* ib, std::uint32_t first, std::uint32_t count);
    std::uint32_t tie_unit() const { return tie_verify_ ? 12u : 8u; }
    Present* present_target(std::uint32_t w, std::uint32_t h);
    // (the MRP's frame: its 2D target's image itself the picture, not copied -- the target given the image a ring's holder had)
    std::vector<Present*> vring_;
    std::size_t vring_next_ = 0;
    Present* present_view(MrpTarget& t);
    void mrp_unshare(MrpTarget& t, bool keep);
    void publish(Present* p, std::uint32_t w, std::uint32_t h);

    std::unique_ptr<GsDevice> dev_;
    GsDeviceExtras* ex_ = nullptr;  // (the device's extras, gs_device_extras.h: null, none -- every path that uses them asks)
    GsCaps caps_;
    const char* tag_ = "gs";
    int scale_ = 1;
    float widen_ = 1.0f;  // (the widened view: GsDeviceExtras::widen, taken at a vsync; 1 without extras)
    // (the widened view) a frame's margin each side, GS pixels: half its width times the widening less 1 (0: none)
    std::uint32_t margin(std::uint32_t fbw) const {
        return widen_ > 1.0f && !mrp_ ? static_cast<std::uint32_t>(std::lround(static_cast<float>(fbw) * 32.0f * (widen_ - 1.0f))) : 0u;
    }
    // (the widened view) the margin of the target a frame is drawn into: the one it has, or (none yet, or of another width) the one
    // target() will give it
    std::uint32_t frame_margin(std::uint32_t fbp, std::uint32_t fbw, std::uint32_t psm) const {
        if (widen_ <= 1.0f || mrp_) return 0u;
        for (const auto& r : rts_)
            if (r->fbp == fbp) return r->fbw == fbw && is16(r->psm) == is16(psm) ? r->mx : margin(fbw);
        return margin(fbw);
    }
    // (the drawing on its own thread) the local memory's lock (rc_gpu.cpp), held around what reads or writes it here
    std::mutex* mem_mu_ = nullptr;
    std::atomic<std::uint32_t> mem_writes_{0};
    struct MemLock {
        std::mutex* m;
        explicit MemLock(std::mutex* mu) : m(mu) { if (m != nullptr) m->lock(); }
        ~MemLock() { if (m != nullptr) m->unlock(); }
        MemLock(const MemLock&) = delete;
        MemLock& operator=(const MemLock&) = delete;
    };
    std::atomic<int> want_scale_{0};  // (set_scale's, for the next vsync: 0 none)
    void rescale(gs::Gs& gs, int n);

    // (the last texture looked up: the next primitive's mostly; until reclaim_textures frees it)
    std::uint64_t tex_last_id_ = 0;
    TexEntry* tex_last_ = nullptr;
    GsImage* dummy_ = nullptr;

    std::array<Slot, kSlots> slots_{};
    int slot_i_ = 0;
    std::uint64_t serial_ = 0, completed_ = 0;

    std::vector<std::unique_ptr<Rt>> rts_;
    // the drawing's own copy of the local memory, where its targets are: their bytes when made or grown, each upload's
    // (upload_bytes, in the GS's order), each download's -- the marked rows reloaded from it (apply_pending), not from the
    // replica's memory, which a later transfer may already have rewritten
    std::vector<std::uint8_t> mem_ = std::vector<std::uint8_t>(4u << 20);
    void mem_from_local(gs::Gs& gs, std::uint32_t lo, std::uint32_t hi) {
        hi = std::min<std::uint32_t>(hi, static_cast<std::uint32_t>(mem_.size()));
        if (lo < hi) std::memcpy(mem_.data() + lo, gs.vram() + lo, hi - lo);
    }
    std::map<std::uint32_t, GsImage*> depths_;
    std::unordered_map<std::uint64_t, TexEntry> texs_;
    std::vector<std::uint64_t> dead_;                                  // texs_ entries replaced, not yet freed
    // (mip_atlas) the atlases made from a decode, by its id: dead with it once a newer decode replaces it
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> atlas_of_;
    // (mip_atlas) an atlas by its levels' decodes -> its key in texs_, by its content: decodes made again with the same texels share it
    std::unordered_map<std::uint64_t, std::uint64_t> atlas_alias_;
    std::uint64_t st_atlas_made_ = 0, st_atlas_shared_ = 0;
    // freed texture images by size, for reuse, each size's in the order they were freed (`at` the serial then): those no texture took
    // for kPoolAge serials destroyed (pool_trim), or the sizes of the levels before kept the pool's places, and their memory, for good
    struct Pooled {
        GsImage* img;
        std::uint64_t at;
    };
    std::unordered_map<std::uint32_t, std::vector<Pooled>> tex_pool_;
    void pool_trim();
    std::size_t tex_pooled_ = 0;
    void reclaim_textures(bool all_old);
    void free_texture(GsImage*& im);
    // the images textures hold, texs_' and the pool's, in bytes. Past kTexBudget the least recently used go before 240 serials are over
    std::uint64_t tex_bytes_ = 0, evicted_at_ = 0;
    static std::uint64_t bytes_of(const GsImage* im) { return std::uint64_t{im->w} * im->h * 4; }
    void destroy_texture(GsImage*& im) {
        if (im != nullptr) tex_bytes_ -= bytes_of(im);
        destroy_image(im);
    }
    void evict_textures(std::uint64_t before, std::uint64_t keep);
    std::uint64_t draw_serial_ = 0;  // the slot's serial as the primitive being drawn began: the textures looked up for it are not older
    GsBuffer* readback_ = nullptr;

    Rt* cur_rt_ = nullptr;
    GsImage* cur_depth_ = nullptr;
    bool rendering_ = false;
    // the batch: primitives with the same state, drawn with one call (two: AFAIL's other half)
    bool batch_open_ = false;
    GsDrawKey bk1_{}, bk2_{};
    bool b_two_ = false;
    const bool two_exact_ = std::getenv(RAC_ENV("TWO_EXACT")) != nullptr;  // (testing: AFAIL's halves primitive by primitive)
    // the pixels the batch's primitives cover (AFAIL's halves: see cover), a bit each, kCovWords words a row; its rows marked
    static constexpr std::uint32_t kCovWords = 32;
    // (the widened view: a 640-pixel frame with its margins at the widest, widen 3, fits; cover() clamps anything wider, as without)
    static_assert(kCovWords * 64 >= 640 * 3, "the coverage's columns: a 640-pixel frame and its margins at widen 3");
    bool moved_ = false;      // (draw: the primitive is wide_, stretch's or edge's: the widened view)
    bool stretched_ = false;  // (stretch's: it reaches into the margins)
    gs::Primitive wide_;
    bool stretch(const gs::Primitive& p);
    bool edge(const gs::Primitive& p);
    // (extras: GsDeviceExtras::copy_depth) the game's depth into a frame's alpha, depth_to_alpha: the depth's copy the draw samples
    // (ztex_ null: none), the next sprite's x
    bool depth_to_alpha(gs::Gs& gs, const gs::Primitive& p);
    GsImage* zcopy_ = nullptr;
    GsBuffer* zvia_ = nullptr;
    const GsImage* ztex_ = nullptr;
    float zalpha_x_ = -1.0f;
    int cov_x_ = 0;  // (cover: the target's margin, the widened view's, its pixels' columns from the image's edge)
    std::vector<std::uint64_t> cov_ = std::vector<std::uint64_t>(kCovWords * kRtRows);
    std::vector<double> cov_z_ = std::vector<double>(kCovWords * 64 * kRtRows);  // (a covered pixel's: the frontmost Z)
    int cov_y0_ = INT32_MAX, cov_y1_ = -1;
    std::uint64_t st_two_breaks_ = 0, st_two_one_ = 0;
    std::unordered_map<std::uint64_t, std::uint32_t> arange_;  // a decode's (TexImage id) alpha: lowest | highest << 8
    GsBuffer* b_buf_ = nullptr;
    std::uint32_t b_first_ = 0, b_count_ = 0, b_unit_ = 0;
    // (an indexed batch: its indices from b_first_ in b_ibuf_, b_count_ of them, into b_buf_'s refs)
    bool b_indexed_ = false;
    GsBuffer* b_ibuf_ = nullptr;
    // (an indexed batch's parts in order -- RAC2_MRP_TIE_INST: its instanced draws among its index ranges --, each drawn with the
    // first key, then each with the second: the halves' order as one range's. inst nullptr: indices [first, first + count) of b_ibuf_)
    struct BatchSeg {
        const GsBuffer* inst = nullptr;
        std::uint32_t first = 0, count = 0;
        std::int32_t vbase = 0;
        std::uint32_t first_inst = 0, ninst = 0;
    };
    std::vector<BatchSeg> b_segs_;
    bool b_segs_on_ = false;  // (the batch has an instanced part: drawn by b_segs_)
    bool add_instanced(const GsDrawKey& k1, const GsDrawKey* k2, const GsBuffer* inst, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                       std::uint32_t first_inst, std::uint32_t ninst);
    std::vector<std::array<std::uint32_t, 256>> pals_;  // the CLUTs this slot pushes
    std::array<std::uint32_t, 256> t8_pal_{};                 // the last T8 CLUT read (draw), for its key:
    std::array<std::uint64_t, 3> t8_pal_key_ = {~0ull, 0, 0};  // the local memory's generation, CBP / CPSM, TEXA
    bool pal_ok_ = false;  // a CLUT can be pushed

    std::vector<std::unique_ptr<Present>> present_;  // the rings' holders (kPresentMost a ring; another size's images: old_pictures_)
    std::vector<Present*> ring_;
    std::size_t ring_next_ = 0;
    std::vector<OldPicture> old_pictures_;
    std::mutex pic_m_;
    GpuPicture latest_{};

    // stats (RAC2_GPU_STATS; RAC2_CORE_STATS: these only, the GS stages' threads kept)
    bool stats_ = std::getenv(RAC_ENV("GPU_STATS")) != nullptr || std::getenv(RAC_ENV("CORE_STATS")) != nullptr;
    bool no_rt16_ = std::getenv(RAC_ENV("NO_RT16_TEX")) != nullptr;  // (testing) 16-bit textures inside 16-bit frames downloaded
    std::uint64_t st_fence_us_ = 0, st_lock_us_ = 0;  // (stats) the game thread's waits on the GPU
    std::uint64_t st_frame_decodes_ = 0;  // the textures left to a frame (p.tex_frame) decoded at the draw all the same
    std::uint64_t st_break_[9] = {};
    std::uint64_t st_ghosts_ = 0, st_ghost_takes_ = 0, st_ghost_settles_ = 0;
    std::uint64_t st_prims_ = 0, st_draws_ = 0, st_tex_up_ = 0, st_copies_ = 0, st_fetches_ = 0, st_t8_ = 0, st_downloads_ = 0, st_rows_up_ = 0;
    std::uint64_t vsyncs_ = 0;
    bool warned_ad_ = false, warned_date_ = false;
    // (RAC2_GPU_PASSES) the kind of the primitive drawn (kPassKinds), set by the outermost draw()
    std::uint64_t pass_kind_ = 0;
    int pass_depth_ = 0;
    static std::uint64_t pass_rt_key(const Rt& rt) {  // (a target's block, format, MRP's or the replica's, size)
        return rt.fbp | static_cast<std::uint64_t>(rt.psm & 0x3f) << 14 | static_cast<std::uint64_t>(rt.sx != 0) << 20 |
               static_cast<std::uint64_t>(rt.color->w) << 24 | static_cast<std::uint64_t>(rt.color->h & 0x3fff) << 44;
    }
    std::uint64_t pass_target_key() const { return 1ull << 63 | pass_rt_key(*cur_rt_); }
    // (outside an instance: a segment of work on `rt`, kPassOutside's `kind`; 0 ends it)
    void pass_outside(std::uint64_t kind, const Rt* rt) {
        if (dev_->passes_on()) dev_->pass_mark(kind == 0 ? 0 : 1ull << 62 | kind << 58 | (rt != nullptr ? pass_rt_key(*rt) : 0), false);
    }
    GsTfrag* tfrag_ = nullptr;  // (the MRP's tfrags on the GPU: the device's; null: their triangles made here)
};

GsCore::~GsCore() {
    if (dev_ == nullptr) return;
    dev_->wait_idle();
    for (Slot& s : slots_) {
        destroy_buffer(s.tie_inst);
        destroy_buffer(s.tie_chk);
        for (GsBuffer*& b : s.verts) destroy_buffer(b);
        for (GsBuffer*& b : s.idx) destroy_buffer(b);
        for (GsBuffer*& b : s.stage) destroy_buffer(b);
        for (GsImage*& im : s.trash) destroy_image(im);
    }
    for (auto& rt : rts_) {
        destroy_image(rt->color);
        destroy_image(rt->copy);
        destroy_image(rt->snap);
    }
    for (auto& [k, im] : depths_) destroy_image(im);
    destroy_image(zcopy_);
    destroy_buffer(zvia_);
    for (auto& [k, t] : mrp_targets_) {
        if (t.rt != nullptr) {
            if (t.spare != nullptr) t.rt->color = t.spare;  // (the shared image the picture's holder's)
            destroy_image(t.rt->color);
            destroy_image(t.rt->copy);
            destroy_image(t.rt->snap);
        }
        destroy_image(t.depth);
    }
    for (Ghost& g : ghosts_) {
        destroy_image(g.rt->color);
        destroy_image(g.rt->copy);
    }
    for (auto& [k, t] : texs_) destroy_image(t.img);
    for (auto& [k, v] : tex_pool_)
        for (Pooled& p : v) destroy_image(p.img);
    for (auto& p : present_) destroy_image(p->img);
    for (OldPicture& o : old_pictures_) destroy_image(o.img);
    destroy_image(dummy_);
    destroy_buffer(readback_);
    destroy_buffer(tie_tpl_);
    destroy_buffer(tie_iref_);
    destroy_buffer(tie_iidx_);
}

// A texture image the GPU is done with: kept for the next texture of its size (up to a limit), or destroyed.
void GsCore::free_texture(GsImage*& im) {
    if (tex_pooled_ < 512 && im != nullptr) {
        tex_pool_[im->w << 16 | im->h].push_back({im, serial_});
        ++tex_pooled_;
        im = nullptr;
    } else {
        destroy_texture(im);
    }
}

// The pool emptied, then the textures last used before the serial `before` destroyed, the oldest first, down to `keep` bytes: only those the
// GPU is done with. One that is drawn again is uploaded again
void GsCore::evict_textures(std::uint64_t before, std::uint64_t keep) {
    for (auto& [k, v] : tex_pool_)
        for (Pooled& p : v) destroy_texture(p.img);
    tex_pool_.clear();
    tex_pooled_ = 0;
    if (tex_bytes_ <= keep) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> old;  // (last use, key)
    for (const auto& [k, t] : texs_)
        if (t.last < before && t.last <= completed_) old.emplace_back(t.last, k);
    std::sort(old.begin(), old.end());
    tex_last_ = nullptr;
    for (const auto& [last, k] : old) {
        if (tex_bytes_ <= keep) break;
        const auto it = texs_.find(k);
        destroy_texture(it->second.img);
        texs_.erase(it);
    }
}

// The pooled images unused for a while destroyed. The GPU is done with them: an image comes to the pool only so (reclaim_textures: its
// last submission completed; new_texture: never used). A texture takes the last freed of its size, so the first ones are the oldest.
void GsCore::pool_trim() {
    static const std::uint64_t age = [] {  // (testing: RAC_ENV("TEX_POOL_AGE"), in serials)
        const char* e = std::getenv(RAC_ENV("TEX_POOL_AGE"));
        return e != nullptr && std::atoi(e) > 0 ? static_cast<std::uint64_t>(std::atoi(e)) : std::uint64_t{3600};
    }();
    for (auto it = tex_pool_.begin(); it != tex_pool_.end();) {
        std::vector<Pooled>& v = it->second;
        std::size_t n = 0;
        while (n < v.size() && v[n].at + age < serial_) destroy_texture(v[n++].img);
        v.erase(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(n));
        tex_pooled_ -= n;
        if (v.empty()) it = tex_pool_.erase(it);
        else ++it;
    }
}

// The replaced textures the GPU is done with freed; with `all_old`, also those unused for a while.
void GsCore::reclaim_textures(bool all_old) {
    std::size_t keep = 0;
    for (std::uint64_t id : dead_) {
        auto it = texs_.find(id);
        if (it == texs_.end() || !it->second.dead) continue;
        if (it->second.last <= completed_) {
            free_texture(it->second.img);
            tex_last_ = nullptr;
            texs_.erase(it);
        } else {
            dead_[keep++] = id;
        }
    }
    dead_.resize(keep);
    if (!all_old) return;
    for (auto it = texs_.begin(); it != texs_.end();) {
        if (!it->second.dead && it->second.last + 240 < serial_ && it->second.last <= completed_) {
            free_texture(it->second.img);
            tex_last_ = nullptr;
            it = texs_.erase(it);
        } else {
            ++it;
        }
    }
}

// (destroyed when the current slot's commands are done)
void GsCore::trash(GsImage*& im) {
    if (im != nullptr) slots_[slot_i_].trash.push_back(im);
    im = nullptr;
}

bool GsCore::init(std::string& error) {
    if (const char* s = std::getenv(RAC_ENV("SCALE"))) scale_ = std::clamp(std::atoi(s), 1, kMaxScale);
    // (the MRP's ties) tie.vert, its buffers; RAC2_MRP_TIE_GPU=0: their triangles made here
    const char* e = std::getenv(RAC_ENV("MRP_TIE_GPU"));
    tie_gpu_ = e == nullptr || std::atoi(e) != 0;
    if (!dev_->init(tie_gpu_, tie_verify_, error)) return false;
    caps_ = dev_->caps();
    tag_ = dev_->tag();
    pal_ok_ = caps_.palette;
    {
        if (tie_gpu_ && (!caps_.tie || (tie_tpl_ = dev_->make_buffer(GsBufferKind::Storage, tie_tpl_bytes())) == nullptr)) tie_gpu_ = false;
        for (int i = 0; i < kSlots && tie_gpu_; ++i) {
            Slot& s = slots_[i];
            // (the moby chunks' records, RAC2_MRP_MOBY_DRAW=1 or 3: room for them too)
            s.tie_inst = dev_->make_buffer(GsBufferKind::Storage,
                                         (mrp::moby_draw_mode() == 1 || mrp::moby_draw_mode() == 3 ? 24ull : 8ull) << 20);
            s.tie_chk = dev_->make_buffer(GsBufferKind::Storage, tie_verify_ ? (64ull << 20) : 256);
            if (s.tie_inst == nullptr || s.tie_chk == nullptr || !dev_->set_tie_buffers(i, tie_tpl_, s.tie_inst, s.tie_chk)) tie_gpu_ = false;
        }
        dev_->use_tie(tie_gpu_);
        std::fprintf(stderr, "[%s] the ties' vertices: %s%s\n", tag_, tie_gpu_ ? "the GPU's (tie.vert)" : "made on the CPU",
                     tie_gpu_ && tie_verify_ ? ", checked" : "");
    }
    // (the MRP's frame: on a device that draws it; else the replica's)
    if (mrp_) {
        std::string why;
        if (!dev_->init_mrp(tie_verify_, why)) {
            std::fprintf(stderr, "[%s] no MRP frame (%s): the replica's picture\n", tag_, why.c_str());
            mrp_ = false;
        } else {
            caps_ = dev_->caps();
            tfrag_ = dev_->tfrag();
            std::fprintf(stderr, "[%s] the MRP's frame (" RAC_ENV("RENDERER") "=mrp): the shown frame buffers' primitives drawn into its targets, the 3D with its depth\n",
                         tag_);
            mrp_assets_ = mrp::texture_assets_start();
            if (mrp::world_native_on()) mrp::world_assets_start();  // (the world's packets by content: the native world's templates)
        }
    }
    dev_->warm_pipelines();
    readback_ = dev_->make_buffer(GsBufferKind::Readback, 64ull * 63 * kRtRows * 4);  // (the widest frame: FBW 63)
    if (readback_ == nullptr) {
        error = "GS: the readback buffer";
        return false;
    }
    dummy_ = dev_->make_image(GsImageKind::Texture, 1, 1);
    if (dummy_ == nullptr) {
        error = "GS: the dummy texture";
        return false;
    }
    begin_slot();
    dev_->clear_texture(dummy_);
    std::fprintf(stderr, "[%s] the GS on the GPU, scale %d\n", tag_, scale_);
    return true;
}

// ---- command buffers ----

void GsCore::begin_slot() {
    Slot& s = slots_[slot_i_];
    if (s.submitted) {
        const auto t0 = std::chrono::steady_clock::now();
        {
            RAC_GS_GPU_ZONE(kDrawFenceWait);
            dev_->wait_slot(slot_i_);
        }
        st_fence_us_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
        s.submitted = false;
        completed_ = std::max(completed_, s.serial);
    }
    for (GsImage*& im : s.trash) destroy_image(im);
    s.trash.clear();
#if RAC_GS_GPU_MRP
    if (tie_verify_) tie_check(s);
#endif
    if (tie_tpl_full_ && tie_tpl_empty_on_ && serial_ >= tie_tpl_emptied_ + kTieTplEvery) {  // (the templates' buffer emptied: no slot draws from it now)
        dev_->wait_idle();
        tie_bases_.clear();
        ++tie_tpl_gen_;
        tie_tpl_off_ = 0;
        tie_tpl_emptied_ = serial_;
        if (st_tie_tpl_empties_++ < 8) std::fprintf(stderr, "[%s] the ties' templates' buffer full: emptied\n", tag_);
    }
    tie_tpl_full_ = false;
    if (tie_inst_full_ && serial_ >= tie_inst_emptied_ + kTieTplEvery) {  // (the instanced draws' refs and indices: as the templates')
        dev_->wait_idle();
        tie_iref_off_ = tie_iidx_off_ = 0;
        ++tie_inst_gen_;
        tie_inst_emptied_ = serial_;
    }
    tie_inst_full_ = false;
    s.tie_off = 0;
    s.tie_serial = 0;
    s.moby_skins.clear();
    s.moby_normals = nullptr;
    dev_->begin_slot(slot_i_);
    s.vi = s.si = 0;
    s.voff = s.soff = 0;
    s.ii = 0;
    s.ioff = 0;
    s.serial = ++serial_;
    pals_.clear();
}

void GsCore::submit_slot() {
    flush_batch();
    end_rendering();
    // (present_view: a picture still shared with its target, copied from since it was shown -- store()'s snap --: the window samples it)
    for (auto& [fbp, t] : mrp_targets_)
        if (t.spare != nullptr && t.rt != nullptr) dev_->present_end(t.rt->color);
#if RAC_GS_GPU_SSE2
    _mm_sfence();  // (copy_wc's stores before the GPU reads them)
#endif
    st_lock_us_ += dev_->submit_slot(slot_i_);
    slots_[slot_i_].submitted = true;
}

// Everything recorded so far done on the GPU; the same slot begun again.
void GsCore::flush_wait() {
    submit_slot();
    begin_slot();
}

void GsCore::make_room(bool flush) {
    if (flush) flush_wait();
    for (int i = 0; i < kSlots; ++i) {  // (the other slots' commands done: their `submitted` stays, begin_slot's wait then returns at once)
        Slot& s = slots_[i];
        if (i == slot_i_) continue;
        if (s.submitted) {
            dev_->wait_slot(i);
            completed_ = std::max(completed_, s.serial);
        }
        for (GsImage*& im : s.trash) destroy_image(im);
        s.trash.clear();
        if (flush) {
            for (GsBuffer*& b : s.stage) destroy_buffer(b);
            s.stage.clear();
        }
    }
    evict_textures(flush ? serial_ : draw_serial_, 0);
    ++room_made_;
}

bool GsCore::make_pair(gs::Gs& gs, std::uint32_t w, std::uint32_t h, GsImage*& color, GsImage*& copy) {
    for (int step = 0;; ++step) {
        color = dev_->make_image(GsImageKind::Target, w, h);
        copy = color != nullptr ? dev_->make_image(GsImageKind::Copy, w, h) : nullptr;
        if (copy != nullptr) return true;
        destroy_image(color);
        if (step == 2) room_failed_ = vsyncs_;
        if (room_failed_ == vsyncs_) break;
        if (step == 1 && !ghosts_.empty()) settle(gs, 0, kVram);
        make_room(step == 1);
    }
    if (targets_failed_++ % 1000 == 0)
        std::fprintf(stderr, "[%s] a render target could not be made: %ux%u, %zu targets and %zu textures (%llu MB) held, %llu times so far\n", tag_, w, h, rts_.size(),
                     texs_.size(), static_cast<unsigned long long>(tex_bytes_ >> 20), static_cast<unsigned long long>(targets_failed_));
    return false;
}

GsBuffer* GsCore::chunk(GsBufferKind kind, std::uint64_t size) {
    GsBuffer* b = dev_->make_buffer(kind, size);
    if (b == nullptr && room_failed_ != vsyncs_) {
        make_room(false);
        b = dev_->make_buffer(kind, size);
        if (b == nullptr) room_failed_ = vsyncs_;
    }
    return b;
}

std::uint8_t* GsCore::stage(std::uint64_t bytes, GsBuffer*& buf, std::uint64_t& off) {
    Slot& s = slots_[slot_i_];
    bytes = (bytes + 15) & ~std::uint64_t{15};
    while (s.si < s.stage.size() && s.soff + bytes > s.stage[s.si]->size) {
        ++s.si;
        s.soff = 0;
    }
    if (s.si == s.stage.size()) {
        GsBuffer* b = chunk(GsBufferKind::Staging, std::max(kChunk * 4, bytes));
        if (b == nullptr) return nullptr;
        s.stage.push_back(b);
        s.soff = 0;
    }
    buf = s.stage[s.si];
    off = s.soff;
    s.soff += bytes;
    return s.stage[s.si]->ptr + off;
}

// ---- render targets ----

// A T8 texture's pages all inside the target's rows (rows past it are other memory)
bool GsCore::t8_inside(const Rt& rt, std::uint32_t tbp, std::uint32_t tbw, int tw, int th) const {
    const std::uint32_t rel = tbp - rt.fbp, ppr8 = std::max(1u, tbw / 2), fbw = std::max(1u, rt.fbw), page_h = rt.page_rows();
    const std::uint32_t pages = ((static_cast<std::uint32_t>(th) + 63) / 64 - 1) * ppr8 + (static_cast<std::uint32_t>(tw) + 127) / 128;
    const std::uint32_t last = (rel * 256 + pages * 8192 - 1) / 8192;
    return (last / fbw + 1) * page_h <= rt.rows;
}

// A texture inside a target holds the GPU's drawing in some of its rows (the uploads marked there read first): else the
// local memory has it all, and the replica's decode is the texture (no copy of the target, no memory read here)
bool GsCore::tex_drawn(gs::Gs& gs, Rt& rt, std::uint32_t tbp, std::uint32_t tbw, std::uint32_t tpsm, int tw, int th) {
    const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c || tpsm == 0x30 || tpsm == 0x31;
    const bool t16 = tpsm == CT16 || tpsm == CT16S || tpsm == Z16 || tpsm == Z16S;
    const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
    const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
    const std::uint32_t lo = tbp * 256 - rt.lo();
    const std::uint32_t hi = lo + ((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr * 8192 +
                             std::max(ppr, (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192;
    const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
    const std::uint32_t y0 = lo / row_bytes * pr, y1 = (hi + row_bytes - 1) / row_bytes * pr;
    if (rt.pend_hi > rt.pend_lo && y0 < rt.pend_hi && y1 > rt.pend_lo) {
        flush_batch();
        end_rendering();
        apply_pending(gs, rt);
    }
    return rt.gpu_dirty && y0 < rt.gd_hi && y1 > rt.gd_lo;
}

Rt* GsCore::rt_at(std::uint32_t addr) {
    for (auto& rt : rts_)
        if (rt->rows != 0 && addr >= rt->lo() && addr < rt->hi()) return rt.get();
    return nullptr;
}

void GsCore::drop_rt(gs::Gs& gs, std::size_t i, bool ghost) {
    Rt& rt = *rts_[i];
    // (extras: a CT32 target another takes the memory of -- `ghost` -- kept aside on the GPU, Ghost)
    if (ghost && ghosts_on() && rt.gpu_dirty && rt.psm == CT32 && rt.fbw != 0 && rt.fbp % 32 == 0 && rt.snap == nullptr && !rt.ui_source) {
        if (pp_rt_ == &rt) pp_end();
        flush_batch();
        end_rendering();
        apply_pending(gs, rt);
        if (cur_rt_ == &rt) cur_rt_ = nullptr;
        Ghost g;
        for (std::uint32_t a = rt.lo() / 8192; a < std::min(rt.hi() / 8192, 512u); ++a)
            if (rt.gpu_pages.test(a)) g.pages.set(a);
        if (g.pages.any()) {
            settle_why_ = "too many ghosts";
            if (ghosts_.size() >= 8) settle(gs, 0, kVram);
            g.rt = std::move(rts_[i]);
            rts_.erase(rts_.begin() + static_cast<long>(i));
            ghosts_.push_back(std::move(g));
            ++st_ghosts_;
            return;
        }
    }
    if (rt.gpu_dirty) download(gs, rt);
    if (cur_rt_ == &rt) {
        flush_batch();
        end_rendering();
        cur_rt_ = nullptr;
    }
    trash(rt.color);
    trash(rt.copy);
    trash(rt.snap);
    rts_.erase(rts_.begin() + static_cast<long>(i));
}

bool GsCore::ghosts_on() const {
    static const bool env_off = std::getenv(RAC_ENV("GPU_GHOSTS")) != nullptr && std::atoi(std::getenv(RAC_ENV("GPU_GHOSTS"))) == 0;
    return ex_ != nullptr && !mrp_ && !env_off;
}

void GsCore::drop_ghosts_empty() {
    std::erase_if(ghosts_, [this](Ghost& g) {
        if (g.pages.any()) return false;
        trash(g.rt->color);
        trash(g.rt->copy);
        return true;
    });
}

// The ghosts' pages in [lo, hi) of the memory, new rows of the target `rt` (their bytes the memory's already, pending): into its
// image, over those rows, image to image; another format's target, or one off a page's start: through the memory
void GsCore::take_ghosts(gs::Gs& gs, Rt& rt, std::uint32_t lo, std::uint32_t hi) {
    if (ghosts_.empty() || lo >= hi) return;
    if (rt.psm != CT32 || rt.fbw == 0 || rt.fbp % 32 != 0 || ex_ == nullptr) {
        settle_why_ = "another format's target";
        if (settle(gs, lo, hi)) mem_from_local(gs, lo, hi);
        return;
    }
    const std::uint32_t a0 = std::max(lo, rt.lo()) / 8192, a1 = std::min({(hi + 8191) / 8192, rt.hi() / 8192, 512u});
    bool hit = false;
    for (const Ghost& g : ghosts_)
        for (std::uint32_t a = a0; a < a1 && !hit; ++a) hit = g.pages.test(a);
    if (!hit) return;
    if (pp_rt_ == &rt) pp_end();
    flush_batch();
    end_rendering();
    apply_pending(gs, rt);  // (the rows as the memory holds them first, the ghosts' pages over them)
    const std::uint32_t s = static_cast<std::uint32_t>(scale_);
    for (Ghost& g : ghosts_) {
        std::vector<GsRect> from, at;
        std::uint32_t r0 = 0xffffffffu, r1 = 0;
        for (std::uint32_t a = a0; a < a1; ++a) {
            if (!g.pages.test(a)) continue;
            g.pages.reset(a);
            const std::uint32_t p = a - g.rt->fbp / 32, q = a - rt.fbp / 32, ow = g.rt->fbw, nw = rt.fbw;
            // (a page at the frame's edge in both, of one width: its margin with it)
            const bool same = ow == nw && p % ow == q % nw && g.rt->mx == rt.mx;
            const std::uint32_t ml = same && p % ow == 0 ? rt.mx : 0, mr = same && p % ow == ow - 1 ? rt.mx : 0;
            from.push_back({static_cast<std::int32_t>((g.rt->mx + p % ow * 64 - ml) * s), static_cast<std::int32_t>(p / ow * 32 * s), (64 + ml + mr) * s, 32 * s});
            at.push_back({static_cast<std::int32_t>((rt.mx + q % nw * 64 - ml) * s), static_cast<std::int32_t>(q / nw * 32 * s), (64 + ml + mr) * s, 32 * s});
            rt.gpu_pages.set(a);
            r0 = std::min(r0, q / nw * 32), r1 = std::max(r1, q / nw * 32 + 32);
        }
        if (from.empty()) continue;
        ex_->move_regions(g.rt->color, rt.color, from, at);
        if (!rt.gpu_dirty) rt.gd_lo = r0, rt.gd_hi = r1;
        rt.gpu_dirty = true;
        rt.gd_lo = std::min(rt.gd_lo, r0), rt.gd_hi = std::max(rt.gd_hi, r1);
        ++st_ghost_takes_;
    }
    rt.copy_valid = false;
    rt.a_forget();
    drop_ghosts_empty();
}

// The ghosts' pages in [lo, hi) of the memory into it (a wait for the GPU): each ghost hit, all its pages. True: some were
bool GsCore::settle(gs::Gs& gs, std::uint32_t lo, std::uint32_t hi) {
    if (ghosts_.empty() || lo >= hi) return false;
    bool any = false;
    for (Ghost& g : ghosts_) {
        bool hit = false;
        for (std::uint32_t a = lo / 8192; a < std::min((hi + 8191) / 8192, 512u) && !hit; ++a) hit = g.pages.test(a);
        if (!hit) continue;
        static const int trace = std::getenv(RAC_ENV("GHOST_TRACE")) != nullptr ? std::atoi(std::getenv(RAC_ENV("GHOST_TRACE"))) : 0;
        static int traced = 0;
        if (trace > 0 && traced++ < trace)
            std::fprintf(stderr, "[%s] ghost of block %x (%u wide) read back for [%x, %x) at vsync %llu, %s\n", tag_, g.rt->fbp, g.rt->fbw * 64, lo, hi,
                         static_cast<unsigned long long>(vsyncs_), settle_why_);
        settle_pages(gs, g);
        any = true;
    }
    if (any) drop_ghosts_empty();
    return any;
}

// A ghost's pages into the memory, only those: the rows they are in read back, each page written as a 64 x 32 frame of its own
// (a page holds the same pixels whatever the frame's width); the memory's other bytes left as they are
void GsCore::settle_pages(gs::Gs& gs, Ghost& g) {
    Rt& rt = *g.rt;
    const std::uint32_t p0 = rt.fbp / 32, w = rt.fbw * 64, iw = w + 2 * rt.mx;
    std::uint32_t r0 = 0xffffffffu, r1 = 0;
    for (std::uint32_t a = p0; a < std::min(p0 + rt.rows / 32 * rt.fbw, 512u); ++a)
        if (g.pages.test(a)) r0 = std::min(r0, (a - p0) / rt.fbw), r1 = std::max(r1, (a - p0) / rt.fbw + 1);
    if (r1 > r0) {
        pp_end();
        flush_batch();
        end_rendering();
        const std::uint32_t y0 = r0 * 32, y1 = r1 * 32;
        dev_->read_rows(rt.color, rt.copy, iw, y0, y1, rt_sx(rt), rt_sy(rt), readback_);
        flush_wait();
        const auto* px = reinterpret_cast<const std::uint32_t*>(readback_->ptr);
        MemLock lock(mem_mu_);
        mem_writes_.fetch_add(1, std::memory_order_acq_rel);
        std::vector<std::uint32_t> page(64 * 32);
        for (std::uint32_t a = p0; a < std::min(p0 + rt.rows / 32 * rt.fbw, 512u); ++a) {
            if (!g.pages.test(a)) continue;
            const std::uint32_t q = a - p0, r = q / rt.fbw, c = q % rt.fbw;
            for (std::uint32_t y = 0; y < 32; ++y)
                std::copy_n(px + static_cast<std::size_t>((r - r0) * 32 + y) * iw + rt.mx + c * 64, 64, page.data() + static_cast<std::size_t>(y) * 64);
            gs.write_ct32_rect(a * 32, 1, 64, 32, page.data());
            mem_from_local(gs, a * 8192, a * 8192 + 8192);
        }
        ++st_downloads_;
        ++st_ghost_settles_;
    }
    g.pages.reset();
}

// (extras) an upload over the ghosts' pages: a page it writes whole the memory's from here on; one it writes in part, the ghost's
// pages into the memory first (settle), the transfer's bytes then over them (the call comes before they are written)
void GsCore::upload_ghosts(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                           std::uint32_t h) {
    const auto [lo, hi] = gs::transfer_bytes(bp, bw, psm, x, y, w, h);
    if (hi <= lo) return;
    bool part = false;
    for (Ghost& g : ghosts_)
        for (std::uint32_t a = lo / 8192; a < std::min((hi + 8191) / 8192, 512u); ++a) {
            if (!g.pages.test(a)) continue;
            bool whole = false;
            if (psm == CT32 && bw != 0 && a * 32 >= bp && (a * 32 - bp) % 32 == 0) {
                const std::uint32_t pg = (a * 32 - bp) / 32, px0 = pg % bw * 64, py0 = pg / bw * 32;
                whole = x <= px0 && x + w >= px0 + 64 && y <= py0 && y + h >= py0 + 32;
            }
            if (whole) g.pages.reset(a);
            else part = true;
        }
    settle_why_ = "an upload over part of a page";
    if (part) settle(gs, lo, hi);
    drop_ghosts_empty();
}

// (extras: GsDeviceExtras::move_regions) the target i taken over by one of another width over the same memory (a blur's steps:
// 256, 128, 64 pixels wide at one block): a GS page (64 pixels wide) holds the same pixels whatever the frame's width, only its
// place in the frame changes, so the pages are moved from image to image, the widened view's margins with them, and what the GPU
// drew stays on the GPU -- no download, no wait. nullptr: not this case (drop_rt's way then; always without extras)
Rt* GsCore::rewiden(gs::Gs& gs, std::size_t i, std::uint32_t fbw) {
    if (ex_ == nullptr || mrp_) return nullptr;
    Rt& o = *rts_[i];
    const std::uint32_t ow = o.fbw, nw = fbw, ph = o.page_rows();
    if (!o.gpu_dirty || ow == 0 || nw == 0 || o.rows == 0 || o.snap != nullptr) return nullptr;
    const std::uint32_t pages = o.rows / ph * ow, rows = (pages + nw - 1) / nw * ph;
    if (rows > kRtRows) return nullptr;
    const std::uint32_t lo = o.hi(), hi = o.lo() + rows / ph * nw * 8192;  // (the new last row's pages the old frame did not have)
    for (std::size_t k = 0; k < rts_.size(); ++k)
        if (k != i && rts_[k]->rows != 0 && rts_[k]->lo() < hi && rts_[k]->hi() > lo) return nullptr;  // (only its new rows' memory: another target over the old rows lies there already)
    auto n = std::make_unique<Rt>();
    n->fbp = o.fbp;
    n->fbw = nw;
    n->psm = o.psm;
    const std::uint32_t sc = static_cast<std::uint32_t>(scale_);
    n->mx = margin(nw);
    const std::uint32_t iw = (nw * 64 + 2 * n->mx) * sc;
    n->color = dev_->make_image(GsImageKind::Target, iw, kRtRows * sc);
    n->copy = n->color != nullptr ? dev_->make_image(GsImageKind::Copy, iw, kRtRows * sc) : nullptr;
    if (n->copy == nullptr) {
        destroy_image(n->color);
        return nullptr;
    }
    std::vector<GsRect> from, at;
    for (std::uint32_t p = 0; p < pages;) {
        const std::uint32_t run = std::min({ow - p % ow, nw - p % nw, pages - p});  // (side by side in both)
        from.push_back({static_cast<std::int32_t>((o.mx + p % ow * 64) * sc), static_cast<std::int32_t>(p / ow * ph * sc), run * 64 * sc, ph * sc});
        at.push_back({static_cast<std::int32_t>((n->mx + p % nw * 64) * sc), static_cast<std::int32_t>(p / nw * ph * sc), run * 64 * sc, ph * sc});
        p += run;
    }
    if (pp_rt_ == &o) pp_end();
    flush_batch();
    end_rendering();
    apply_pending(gs, o);
    n->rows = rows;
    // (the rows as the memory holds them first -- the margins black --, the old target's pages moved over them)
    // (only the new last row's pages need the memory: the moved pages go over the rest -- unless the margins are black, the whole then)
    if (hi > lo) {
        mem_from_local(gs, lo, hi);
        n->pend_lo = rows - ph, n->pend_hi = rows;
    }
    if (n->mx != 0) n->pend_lo = 0, n->pend_hi = rows;
    apply_pending(gs, *n);
    if (!ex_->move_regions(o.color, n->color, from, at)) {
        destroy_image(n->color);
        destroy_image(n->copy);
        return nullptr;
    }
    // (the rows drawn: those the drawn pages are in now)
    n->gpu_dirty = true;
    n->gd_lo = o.gd_lo / ph * ow / nw * ph;
    n->gd_hi = std::min(rows, (((o.gd_hi + ph - 1) / ph * ow - 1) / nw + 1) * ph);
    n->gpu_pages = o.gpu_pages;  // (by the memory's address: the same pages)
    if (cur_rt_ == &o) cur_rt_ = nullptr;
    trash(o.color);
    trash(o.copy);
    rts_[i] = std::move(n);
    Rt* r = rts_[i].get();
    if (hi > lo) take_ghosts(gs, *r, lo, hi);
    return r;
}

Rt* GsCore::target(gs::Gs& gs, std::uint32_t fbp, std::uint32_t fbw, std::uint32_t psm, std::uint32_t rows) {
    Rt* rt = nullptr;
    for (std::size_t i = 0; i < rts_.size(); ++i) {
        Rt& r = *rts_[i];
        if (r.fbp != fbp) continue;
        if (r.fbw == fbw && is16(r.psm) == is16(psm)) {
            rt = &r;
        } else {  // the same memory as another frame: its pixels to the local memory, the new target takes them from there
            if (r.psm == psm) rt = rewiden(gs, i, fbw);  // (extras: its pages moved on the GPU instead)
            if (rt == nullptr) drop_rt(gs, i, true);
        }
        break;
    }
    const std::uint32_t pr = is16(psm) ? 64 : 32;
    rows = std::min(kRtRows, (rows + pr - 1) / pr * pr);
    if (rt == nullptr) {
        auto n = std::make_unique<Rt>();
        n->fbp = fbp;
        n->fbw = fbw;
        n->psm = psm;
        n->mx = margin(fbw);
        const std::uint32_t w = (fbw * 64 + 2 * n->mx) * static_cast<std::uint32_t>(scale_), h = kRtRows * static_cast<std::uint32_t>(scale_);
        if (!make_pair(gs, w, h, n->color, n->copy)) return nullptr;
        std::fprintf(stderr, "[%s] render target: block %x, %u pixels wide, psm %x\n", tag_, fbp, fbw * 64, psm);
        rts_.push_back(std::move(n));
        rt = rts_.back().get();
    }
    if (is32(psm) && is32(rt->psm)) rt->psm = psm;  // (CT24 / CT32: the same image)
    if (rows > rt->rows) {
        // the new rows: as the local memory holds them; another target in their memory goes there first
        const std::uint32_t old = rt->rows;
        const std::uint32_t lo = rt->fbp * 256 + old / pr * std::max(1u, fbw) * 8192, hi = rt->fbp * 256 + rows / pr * std::max(1u, fbw) * 8192;
        for (std::size_t i = 0; i < rts_.size();) {
            Rt& o = *rts_[i];
            if (&o != rt && o.rows != 0 && o.lo() < hi && o.hi() > lo) {
                drop_rt(gs, i, true);
                continue;
            }
            ++i;
        }
        if (cur_rt_ == rt) {
            flush_batch();
            end_rendering();
        }
        rt->rows = rows;
        rt->pend_lo = rt->pend_hi > rt->pend_lo ? std::min(rt->pend_lo, old) : old;
        rt->pend_hi = rows;
        mem_from_local(gs, lo, hi);
        take_ghosts(gs, *rt, lo, hi);
    }
    return rt;
}

// (the MRP's ambient occlusion, docs/mrp-ao.md) over the target's 3D, from its depth: MXAO, at its own resolution or half of it
void GsCore::mrp_ao(MrpTarget& t) {
    t.ao_due = false;
    t.ao_done = true;
    static const int env_mode = std::getenv(RAC_ENV("AO")) != nullptr ? std::atoi(std::getenv(RAC_ENV("AO"))) : -1;  // (wins: 0 .. 6)
    static const int env_int = std::getenv(RAC_ENV("AO_INTENSITY")) != nullptr ? std::atoi(std::getenv(RAC_ENV("AO_INTENSITY"))) : -1;  // (percent)
    const int mode = env_mode >= 0 ? env_mode : ao_mode_.load(std::memory_order_relaxed);
    if (mode <= 0 || t.rt == nullptr || t.depth == nullptr || !caps_.ao) return;
    const float tx = hooks().view_tan_x(), ty = hooks().view_tan_y();
    if (!(tx > 0.0f) || !(ty > 0.0f)) return;
    Rt& r = *t.rt;
    flush_batch();
    end_rendering();
    GsAo a;
    // (1 MXAO, 2 MXAO 1/2; 3 .. 6 SSAO, SSAO+, HBAO, GTAO: the engine's other modes, rac/look/glsl.h kAoBody -- a device that
    // has no shader for them draws none)
    a.shader = mode >= 3 ? mode - 2 : rac::look::kAoMxao;
    a.half = mode == 2;
    a.w = r.color->w;
    a.h = std::min(r.color->h, static_cast<std::uint32_t>(std::ceil(static_cast<float>(r.rows) * r.sy)));
    // (the projection: the view's tangents at the picture's half width and height -- 256 and 224 GS pixels from its centre)
    a.cx = t.ao_cx * r.sx;
    a.cy = t.ao_cy * r.sy;
    a.fx = 256.0f * r.sx / tx;
    a.fy = 0.5f * static_cast<float>(r.rows) * r.sy / ty;  // (half the 3D's rows: 208 of the 416 the game draws its 3D on)
    // (the depth's distances in world units: the MRP's 1 / w runs in sixteenths of the world's -- measured: Ratchet 90 of them away
    // at the size on the screen a 5.6 units' distance gives him --, so MXAO's reach is rac1-native's, 2.5 units)
    a.depth = kMrpDepth / 16.0f;
    a.show = std::getenv(RAC_ENV("AO_SHOW")) != nullptr;  // (testing: the occlusion itself, grey)
    static const int env_radius = std::getenv(RAC_ENV("AO_RADIUS")) != nullptr ? std::atoi(std::getenv(RAC_ENV("AO_RADIUS"))) : -1;  // (testing: percent of a unit)
    const rac::look::AoTuning tune = rac::look::ao_tuning(a.shader);
    if (a.shader != rac::look::kAoMxao) a.radius = tune.radius, a.bias = tune.bias;
    if (env_radius > 0) a.radius = static_cast<float>(env_radius) / 100.0f;
    a.strength = tune.strength * static_cast<float>(env_int >= 0 ? env_int : ao_intensity_.load(std::memory_order_relaxed)) / 100.0f;
    // (the mobys' share, RAC_ENV("AO_MOBY") percent: rac1's RAC1_AO_MOBY, 40 there; here 100 -- all of it, as before -- until it is
    // chosen, and only where the device marks them)
    static const int env_moby = std::getenv(RAC_ENV("AO_MOBY")) != nullptr ? std::atoi(std::getenv(RAC_ENV("AO_MOBY"))) : 100;
    if (caps_.ao_marks) a.moby = static_cast<float>(std::clamp(env_moby, 0, 100)) / 100.0f;
    pass_outside(3, &r);
    if (dev_->ambient_occlusion(r.color, t.depth, a)) r.copy_valid = false;
    pass_outside(0, nullptr);
}

// ---- the sun's shadows and rays (docs/graphics.md) ----

// The frame's mark: its solid 3D is drawn, its effects are not
void GsCore::look_mark(const gs::Primitive& p) {
    flush_batch();
    look_marked_ = vsyncs_;
    LookView v;
    auto it = mrp_targets_.find(bits(p.st.frame, 0, 9) * 32);
    const int shadows = shadows_level(), rays = rays_level();
    if (!mrp_ || (shadows == 0 && rays == 0) || it == mrp_targets_.end() || it->second.rt == nullptr || !it->second.drawn ||
        !hooks().look_view(p.group & ~kLookMark, v)) {
        dev_->casters_forget();
        return;
    }
    MrpTarget& t = it->second;
    t.ao_cx = 2048.0f - static_cast<float>(bits(p.st.xyoffset, 0, 16)) / 16.0f;
    t.ao_cy = 2048.0f - static_cast<float>(bits(p.st.xyoffset, 32, 16)) / 16.0f;
    if (shadows != 0) mrp_shadows(t, v);
    dev_->casters_forget();
    t.look = v;
    t.look_due = rays != 0 && v.weight > 0.0f;
}

bool GsCore::look_region(const MrpTarget& t, const LookView& v, GsLookView& out) {
    const float tx = v.tan_x > 0.0f ? v.tan_x : hooks().view_tan_x(), ty = v.tan_y > 0.0f ? v.tan_y : hooks().view_tan_y();
    if (t.rt == nullptr || t.depth == nullptr || !(tx > 0.0f) || !(ty > 0.0f)) return false;
    const Rt& r = *t.rt;
    // (the projection and the distances' unit: mrp_ao's)
    out.w = r.color->w;
    out.h = std::min(r.color->h, static_cast<std::uint32_t>(std::ceil(static_cast<float>(r.rows) * r.sy)));
    out.cx = t.ao_cx * r.sx, out.cy = t.ao_cy * r.sy;
    out.fx = 256.0f * r.sx / tx, out.fy = 0.5f * static_cast<float>(r.rows) * r.sy / ty;
    out.depth = kMrpDepth / 16.0f;
    out.sky = mrp_sky_d_ * 1.02f;
    std::copy(v.right, v.right + 3, out.right), std::copy(v.down, v.down + 3, out.down);
    std::copy(v.ahead, v.ahead + 3, out.ahead), std::copy(v.eye, v.eye + 3, out.eye);
    return out.w >= 8 && out.h >= 8;
}

void GsCore::mrp_shadows(MrpTarget& t, const LookView& v) {
    GsShadows s;
    if (!(v.weight > 0.02f) || !(v.shadows > 0.0f) || !look_region(t, v, s.view)) return;
    look::CascadeOptions o;
    const int level = shadows_level();
    o.texels = level >= 3 ? 3072 : level == 2 ? 2048 : 1024;  // (three of a size: an array image)
    o.keep = false;           // (what casts is the frame's own draws: every map drawn again every frame)
    look::CascadeView c;
    const auto vec = [](const float* p, float k) { return scene::Vec3{p[0] * k, p[1] * k, p[2] * k}; };
    c.eye = vec(v.eye, 1), c.right = vec(v.right, 1), c.up = vec(v.down, -1), c.ahead = vec(v.ahead, 1);
    c.tan_x = 0.5f * static_cast<float>(s.view.w) / s.view.fx, c.tan_y = 0.5f * static_cast<float>(s.view.h) / s.view.fy;
    s.to = vec(v.to, 1);
    sun_fit_.fit(c, s.to, o);
    std::copy(std::begin(sun_fit_.at), std::end(sun_fit_.at), std::begin(s.at));
    s.texels = o.texels;
    s.weight = std::min(v.weight, 1.0f), s.strength = v.shadows, s.away = v.away;
    std::copy(v.key, v.key + 3, s.key);
    s.fog_near = v.fog_near, s.fog_far = v.fog_far, s.clear_near = v.clear_near, s.clear_far = v.clear_far;
    Rt& r = *t.rt;
    end_rendering();
    pass_outside(3, &r);
    if (dev_->sun_shadows(r.color, t.depth, s)) r.copy_valid = false;
    pass_outside(0, nullptr);
}

void GsCore::mrp_rays(MrpTarget& t) {
    t.look_due = false;
    const LookView& v = t.look;
    GsRays g;
    look::RaysIn in;
    in.level = rays_level();
    if (in.level == 0 || !look_region(t, v, g.view)) return;
    // (the sun's place on the picture, 0 .. 1 from its top left)
    const auto along = [&](const float* a) { return a[0] * v.to[0] + a[1] * v.to[1] + a[2] * v.to[2]; };
    const float z = along(v.ahead), w = static_cast<float>(g.view.w), h = static_cast<float>(g.view.h);
    in.clip[0] = 2.0f * (g.view.cx * z + g.view.fx * along(v.right)) / w - z;
    in.clip[1] = 2.0f * (g.view.cy * z + g.view.fy * along(v.down)) / h - z;
    in.clip[3] = z;
    std::copy(v.key, v.key + 3, in.key);
    in.weight = v.weight, in.strength = v.rays;
    in.w = static_cast<int>(g.view.w), in.h = static_cast<int>(g.view.h);
    if (!look::rays_pass(in, g.pass)) return;
    Rt& r = *t.rt;
    flush_batch();
    end_rendering();
    pass_outside(3, &r);
    if (dev_->sun_rays(r.color, t.depth, g)) r.copy_valid = false;
    pass_outside(0, nullptr);
}

// (the MRP's frame) the target for the frame buffer `like` is: made as large; cleared at its first draw after it was shown. The GS
// clears nothing by itself: with `keep`, that draw blends over the frame as it was (a fade over a scene no longer drawn), its colour
// is kept and only its depth cleared
Rt* GsCore::mrp_target(const Rt& like, bool keep) {
    MrpTarget& t = mrp_targets_[like.fbp];
    // (its size: the frame buffer's at the MRP's scale -- the window's, or the replica's before the window gave one)
    const std::uint32_t gw = std::max(1u, like.fbw) * 64;
    // (the 3D's targets at the Render Resolution; the 2D's at the window's)
    const bool ui = like.ui_source;
    const float pc = !mrp_2d_native_ || (!ui && mrp_3d_fbps_.count(like.fbp) != 0) ? mrp_pc_ : 1.0f;
    const std::uint32_t w = mrp_sx_ > 0 ? static_cast<std::uint32_t>(std::ceil(static_cast<float>(gw) * mrp_sx_ * pc)) : like.color->w;
    // (its rows: the game draws a frame buffer's first 448 at most -- the display's; 416 for the 3D, 256 for the ship's monitor --, so
    // the MRP's target holds kMrpRows of the GS's 1024: half the memory -- 5120 x 3545 a target at 32:9 before, its copy and depth as
    // large, the 2 GB of a Radeon 890M nearly full -- and of what a whole target's clear and copy cost. RAC2_MRP_ROWS=1024: as before)
    static const std::uint32_t mrp_rows = [] {
        const char* e = std::getenv(RAC_ENV("MRP_ROWS"));
        return e != nullptr && std::atoi(e) > 0 ? std::min<std::uint32_t>(kRtRows, static_cast<std::uint32_t>(std::atoi(e))) : kMrpRows;
    }();
    // (the scale as the whole 1024 rows' image had it -- the same pixels --, the image only its first rows)
    const std::uint32_t h_all = mrp_sy_ > 0 ? static_cast<std::uint32_t>(std::ceil(static_cast<float>(kRtRows) * mrp_sy_ * pc * t.ky)) : like.color->h;
    const std::uint32_t h = mrp_sy_ > 0 ? (h_all * mrp_rows + kRtRows - 1) / kRtRows : h_all;
    if (t.rt == nullptr || t.rt->color->w != w || t.rt->color->h != h) {
        GsImage* frozen = nullptr;
        std::vector<std::uint8_t> frozen_bytes;
        if (t.rt != nullptr) {
            if (cur_rt_ == t.rt.get()) {
                flush_batch();
                end_rendering();
                cur_rt_ = nullptr;
                cur_depth_ = nullptr;
            }
            mrp_unshare(t, false);  // (the shared image the picture's)
            trash(t.rt->color);
            trash(t.rt->copy);
            trash(t.depth);
            if (ui && t.rt->snap && !t.rt->snap_bytes.empty()) {
                frozen = t.rt->snap;
                t.rt->snap = nullptr;
                frozen_bytes = std::move(t.rt->snap_bytes);
            }
            trash(t.rt->snap);
        }
        t.rt = std::make_unique<Rt>();
        t.rt->fbp = like.fbp;
        t.rt->fbw = like.fbw;
        t.rt->psm = like.psm;
        t.rt->rows = like.rows;
        t.rt->sx = static_cast<float>(w) / static_cast<float>(gw);
        t.rt->sy = static_cast<float>(h_all) / static_cast<float>(kRtRows);
        for (int attempt = 0; attempt < 2; ++attempt) {
            t.rt->color = dev_->make_image(GsImageKind::MrpTarget, w, h);
            // (as large as the target: an MrpTarget image, drawn into by an in-place pass -- pp_rt_)
            t.rt->copy = dev_->make_image(std::max(w, gw) == w && std::max(h, kRtRows) == h ? GsImageKind::MrpTarget : GsImageKind::Copy, std::max(w, gw),
                                          std::max(h, kRtRows));
            t.depth = dev_->make_image(caps_.ao ? GsImageKind::MrpDepth : GsImageKind::Depth, w, h);
            if ((t.rt->color != nullptr && t.rt->copy != nullptr && t.depth != nullptr) || attempt == 1 || room_failed_ == vsyncs_) break;
            destroy_image(t.rt->color);
            destroy_image(t.rt->copy);
            destroy_image(t.depth);
            make_room(false);
        }
        if (t.rt->color == nullptr || t.rt->copy == nullptr || t.depth == nullptr) {
            std::fprintf(stderr, "[%s] the MRP's target could not be made\n", tag_);
            destroy_image(t.rt->color);
            destroy_image(t.rt->copy);
            destroy_image(t.depth);
            trash(frozen);
            mrp_targets_.erase(like.fbp);
            return nullptr;
        }
        if (ui) {
            // The upload which starts this pass preceded the new target.
            // Reapply it here. Resize the frozen scene once on entry, so
            // subsequent matching transfers still restore the GPU picture.
            t.rt->pend_hi = std::min(like.rows, mrp_rows);
            if (frozen) {
                t.rt->snap = dev_->make_image(GsImageKind::Copy, w, h);
                if (t.rt->snap) {
                    flush_batch();
                    end_rendering();
                    dev_->blit_image(frozen, {0, 0, frozen->w, frozen->h}, t.rt->snap, {0, 0, w, h}, true);
                    t.rt->snap_bytes = std::move(frozen_bytes);
                }
                trash(frozen);
            }
            std::fprintf(stderr, "[mrp] UI target %x: %ux%u, native display scale\n", like.fbp, w, h);
        }
        t.shown = true;
        t.drawn = false;
    }
    t.rt->rows = std::max(t.rt->rows, like.rows);
    if (t.shown) {  // (its picture shown: the next frame's from clear)
        t.look_due = false;
        dev_->casters_forget();  // (what was drawn after the last frame's mark casts nothing in this one)
        // (RAC2_MRP_CLEAR_OUTSIDE, 1 by default; 0 as before: only when this target is the one drawn) the clears outside any rendering
        // -- with another target being drawn they were recorded inside its rendering instance, which Vulkan does not allow (the
        // validation layer's VUID-vkCmdClearColorImage-renderpass; docs/mrp-performance.md, the ninth round). The next draw begins
        // its target's rendering again
        static const bool outside = [] {
            const char* e = std::getenv(RAC_ENV("MRP_CLEAR_OUTSIDE"));
            return e == nullptr || std::atoi(e) != 0;
        }();
        if (cur_rt_ == t.rt.get() || (outside && rendering_)) {
            flush_batch();
            end_rendering();
        }
        const bool kept = keep && t.drawn;
        mrp_unshare(t, kept);
        if (!kept) {
            dev_->clear_target(t.rt->color);
            t.rt->a_forget();
        }
        dev_->clear_depth(t.depth);
        t.shown = false;
        t.drawn = true;
    }
    return t.rt.get();
}

GsImage* GsCore::depth_for(std::uint32_t zbp, std::uint32_t w, std::uint32_t h) {
    GsImage*& d = depths_[zbp];
    if (d != nullptr && d->w >= w && d->h >= h) return d;
    if (d != nullptr) {
        if (cur_depth_ == d) {
            flush_batch();
            end_rendering();
            cur_depth_ = nullptr;
        }
        trash(d);
    }
    d = dev_->make_image(GsImageKind::Depth, w, h);
    if (d == nullptr && room_failed_ != vsyncs_) {
        make_room(false);
        d = dev_->make_image(GsImageKind::Depth, w, h);
    }
    if (d == nullptr) {
        std::fprintf(stderr, "[%s] a depth buffer could not be made\n", tag_);
        depths_.erase(zbp);
        return nullptr;
    }
    flush_batch();
    end_rendering();
    dev_->clear_depth(d);
    return d;
}

// The rows the local memory holds newer drawn into the target's image (outside a rendering).
void GsCore::apply_pending(gs::Gs&, Rt& rt) {
    if (rt.pend_hi <= rt.pend_lo) return;
    if (pp_rt_ == &rt) pp_end();
    if (mrp_)
        if (auto mt = mrp_targets_.find(rt.fbp); mt != mrp_targets_.end() && mt->second.rt.get() == &rt) mrp_unshare(mt->second, true);
    rt.a_forget();  // (the memory's alpha: not known)
    const std::uint32_t y0 = rt.pend_lo, y1 = std::min(rt.pend_hi, rt.rows);
    rt.pend_lo = rt.pend_hi = 0;
    if (y1 <= y0) return;
    // (those rows the memory's from here on, on the GPU too: no longer drawn rows the memory lacks)
    rt.pages_current(y0, y1);
    if (rt.gpu_dirty && y0 < rt.gd_hi && y1 > rt.gd_lo) {
        if (y0 <= rt.gd_lo && y1 >= rt.gd_hi) rt.gpu_dirty = false;
        else if (y0 <= rt.gd_lo) rt.gd_lo = y1;
        else if (y1 >= rt.gd_hi) rt.gd_hi = y0;
    }
    const float sx = rt_sx(rt), sy = rt_sy(rt);
    if (rt.snap) {
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        const std::uint32_t lo = y0 / pr * row_bytes, hi = (y1 + pr - 1) / pr * row_bytes;
        if (hi > lo && hi <= rt.snap_bytes.size() && rt.lo() + hi <= mem_.size() &&
            std::memcmp(mem_.data() + rt.lo() + lo, rt.snap_bytes.data() + lo, hi - lo) == 0) {
            const auto iy0 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, static_cast<std::int32_t>(rt.snap->h));
            const auto iy1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), iy0, static_cast<std::int32_t>(rt.snap->h));
            if (iy1 > iy0) dev_->copy_image(rt.snap, GsRect{0, iy0, rt.color->w, static_cast<std::uint32_t>(iy1 - iy0)}, rt.color, 0, iy0);
            rt.copy_valid = false;
            return;
        }
    }
    const std::uint32_t w = rt.fbw * 64, iw = w + 2 * rt.mx, h = y1 - y0;
    GsBuffer* buf;
    std::uint64_t off;
    auto* px = reinterpret_cast<std::uint32_t*>(stage(static_cast<std::uint64_t>(iw) * h * 4, buf, off));
    if (px == nullptr) return;
    if (rt.mx != 0)  // (the margins: the memory has none)
        for (std::uint32_t y = 0; y < h; ++y) {
            std::memset(px + static_cast<std::size_t>(y) * iw, 0, static_cast<std::size_t>(rt.mx) * 4);
            std::memset(px + static_cast<std::size_t>(y) * iw + rt.mx + w, 0, static_cast<std::size_t>(rt.mx) * 4);
        }
    // (from the drawing's copy of the memory, mem_: the replica's may hold a later transfer's bytes already)
    std::vector<std::uint32_t> half(is16(rt.psm) ? w : 0);  // (16-bit pixels read here, not back from the staging memory)
    for (std::uint32_t y = 0; y < h; ++y) {
        // (a 24-bit frame: its alpha the memory's upper byte, which the GS never draws -- a T8 texture inside the frame reads it)
        std::uint32_t* row = px + static_cast<std::size_t>(y) * iw + rt.mx;
        if (!is16(rt.psm)) {
            gs::Gs::read_row_in(mem_.data(), rt.psm == CT24 ? CT32 : rt.psm, rt.fbp, rt.fbw, y0 + y, 0, w, row);
            continue;
        }
        gs::Gs::read_row_in(mem_.data(), rt.psm, rt.fbp, rt.fbw, y0 + y, 0, w, half.data());
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t v = half[x];
            row[x] = ((v & 0x1f) << 3) | (((v >> 5) & 0x1f) << 11) | (((v >> 10) & 0x1f) << 19) | ((v & 0x8000) ? 0x80000000u : 0u);
        }
    }
    st_rows_up_ += h;
    dev_->upload_rows(rt.color, rt.copy, buf, off, iw, y0, y1, sx, sy);
    rt.copy_valid = false;
}

// The target's copy (the image its textures sample) brought up to date where the rectangle (x0, y0, x1, y1) a primitive samples
// needs it: only what was drawn since the last copy is copied.
void GsCore::refresh_copy(gs::Gs& gs, Rt& rt, int x0, int y0, int x1, int y1) {
    const bool pending = rt.pend_hi > rt.pend_lo;
    if (rt.copy_valid && !pending && !rt.dirty_in(x0, y0, x1, y1)) return;
    flush_batch();
    end_rendering();
    apply_pending(gs, rt);
    pass_outside(1, &rt);
    std::vector<GsRect> regions;
    const float fx = rt_sx(rt), fy = rt_sy(rt);
    const int W = static_cast<int>(rt.color->w), H = std::min(static_cast<int>(rt.color->h), static_cast<int>(std::ceil(static_cast<float>(rt.rows) * fy)));
    const int mx = static_cast<int>(rt.mx);
    auto add = [&](int ax0, int ay0, int ax1, int ay1) {
        ax0 += mx, ax1 += mx;
        ax0 = std::max(0, static_cast<int>(std::floor(static_cast<float>(ax0) * fx)));
        ay0 = std::max(0, static_cast<int>(std::floor(static_cast<float>(ay0) * fy)));
        ax1 = std::min(W, static_cast<int>(std::ceil(static_cast<float>(ax1) * fx)));
        ay1 = std::min(H, static_cast<int>(std::ceil(static_cast<float>(ay1) * fy)));
        if (ax1 <= ax0 || ay1 <= ay0) return;
        regions.push_back({ax0, ay0, static_cast<std::uint32_t>(ax1 - ax0), static_cast<std::uint32_t>(ay1 - ay0)});
    };
    if (!rt.copy_valid) add(-mx, 0, static_cast<int>(std::max(1u, rt.fbw) * 64) + mx, static_cast<int>(rt.rows));
    else
        for (const auto& d : rt.dirty) add(d[0], d[1], d[2], d[3]);
    dev_->copy_regions(rt.color, rt.copy, regions);
    rt.copy_valid = true;
    rt.dirty.clear();
    ++st_copies_;
    pass_outside(0, nullptr);
}

// The target's pixels into the local memory (waits for the GPU).
void GsCore::download(gs::Gs& gs, Rt& rt, std::uint32_t y0, std::uint32_t y1) {
    pp_end();
    flush_batch();
    end_rendering();
    apply_pending(gs, rt);
    const std::uint32_t prow = rt.page_rows();
    y0 = y0 / prow * prow;
    y1 = std::min(rt.rows, (std::min(y1, rt.rows) + prow - 1) / prow * prow);
    if (rt.gpu_dirty && (y1 <= rt.gd_lo || y0 >= rt.gd_hi)) return;  // (rows the GPU did not draw: the memory has them)
    const bool whole = y0 <= rt.gd_lo && y1 >= rt.gd_hi;
    const std::uint32_t w = rt.fbw * 64, iw = w + 2 * rt.mx, h = y1 > y0 ? y1 - y0 : 0;
    if (w == 0 || h == 0) return;
    const float sx = rt_sx(rt), sy = rt_sy(rt);
    dev_->read_rows(rt.color, rt.copy, iw, y0, y1, sx, sy, readback_);
    if (sx != 1.0f || sy != 1.0f) rt.copy_valid = false;  // (the copy took the scaled-down rows)
    flush_wait();
    const auto* px = reinterpret_cast<const std::uint32_t*>(readback_->ptr);
    MemLock lock(mem_mu_);
    mem_writes_.fetch_add(1, std::memory_order_acq_rel);
    if (hooks().race_checking()) race_rows(rt, y0, y1, true, "download");
    if (is32(rt.psm)) {
        std::vector<std::uint32_t> out;
        if (rt.mx == 0) out.assign(px, px + static_cast<std::size_t>(w) * h);
        else {  // (the widened view: the frame's columns, without the margins)
            out.resize(static_cast<std::size_t>(w) * h);
            for (std::uint32_t y = 0; y < h; ++y) std::copy_n(px + static_cast<std::size_t>(y) * iw + rt.mx, w, out.data() + static_cast<std::size_t>(y) * w);
        }
        if (rt.psm == CT24 || rt.psm == Z24) {  // (the upper byte the frame does not write: the memory's)
            std::vector<std::uint32_t> mem(w);
            for (std::uint32_t y = 0; y < h; ++y) {
                gs.read_row(CT32, rt.fbp, rt.fbw, y0 + y, 0, w, mem.data());
                std::uint32_t* row = out.data() + static_cast<std::size_t>(y) * w;
                for (std::uint32_t x = 0; x < w; ++x) row[x] = (row[x] & 0xffffffu) | (mem[x] & 0xff000000u);
            }
        }
        gs.write_ct32_rect(rt.fbp + y0 / 32 * std::max(1u, rt.fbw) * 32, rt.fbw, w, h, out.data());
    } else {
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x) {
                const std::uint32_t c = px[static_cast<std::size_t>(y) * iw + rt.mx + x];
                const std::uint32_t v = ((c & 0xff) >> 3) | (((c >> 8) & 0xff) >> 3 << 5) | (((c >> 16) & 0xff) >> 3 << 10) |
                                        ((c & 0x80000000u) ? 0x8000u : 0u);
                gs.write_pixel(rt.psm, rt.fbp, rt.fbw, x, y0 + y, v);
            }
    }
    {
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        mem_from_local(gs, rt.lo() + y0 / pr * row_bytes, rt.lo() + (y1 + pr - 1) / pr * row_bytes);
    }
    rt.pages_current(y0, y1);
    if (whole) rt.gpu_dirty = false;
    else if (y0 <= rt.gd_lo) rt.gd_lo = y1;  // (the drawn rows left: still one range)
    else if (y1 >= rt.gd_hi) rt.gd_hi = y0;
    ++st_downloads_;
}

GsImage* GsCore::texture(const gs::TexImage& t) {
    if (tex_last_ != nullptr && tex_last_id_ == t.id) {
        tex_last_->last = serial_;
        tex_last_->dead = false;
        return tex_last_->img;
    }
    auto it = texs_.find(t.id);
    if (it != texs_.end()) {
        it->second.last = serial_;
        it->second.dead = false;  // (a decode replaced, then taken again by its content: kept; dead_ skips it)
        tex_last_id_ = t.id;
        tex_last_ = &it->second;
        return it->second.img;
    }
    if (t.w <= 0 || t.h <= 0 || t.px.size() < static_cast<std::size_t>(t.w) * t.h) return nullptr;
    if (t.prev != 0) {  // the decode it replaces is dead
        auto p = texs_.find(t.prev);
        if (p != texs_.end() && !p->second.dead) {
            p->second.dead = true;
            dead_.push_back(t.prev);
        }
    }
    return new_texture(t.id, static_cast<std::uint32_t>(t.w), static_cast<std::uint32_t>(t.h), t.display().data());
}

// A texture image under `key` in texs_, `w` x `h` RGBA8 pixels uploaded
GsImage* GsCore::new_texture(std::uint64_t key, std::uint32_t w, std::uint32_t h, const std::uint32_t* px) {
    TexEntry e;
    static const std::uint64_t kTexBudget = [] {  // (testing: RAC_ENV("TEX_MB"))
        const char* v = std::getenv(RAC_ENV("TEX_MB"));
        return (v != nullptr && std::atoi(v) > 0 ? static_cast<std::uint64_t>(std::atoi(v)) : std::uint64_t{1024}) << 20;
    }();
    if (tex_bytes_ > kTexBudget && evicted_at_ != serial_) {
        evicted_at_ = serial_;
        evict_textures(std::min(draw_serial_, serial_ - std::min<std::uint64_t>(serial_, 8)), kTexBudget / 2);
    }
    const std::uint32_t size_key = w << 16 | h;
    auto pooled = tex_pool_.find(size_key);
    if (pooled != tex_pool_.end() && !pooled->second.empty()) {
        e.img = pooled->second.back().img;
        pooled->second.pop_back();
        --tex_pooled_;
    } else {
        for (int attempt = 0; attempt < 2 && e.img == nullptr; ++attempt) {
            if (attempt == 1 && room_failed_ == vsyncs_) break;
            if (attempt == 1) make_room(false);  // (out of descriptors or memory)
            e.img = dev_->make_image(GsImageKind::Texture, w, h);
        }
        if (e.img == nullptr) {
            room_failed_ = vsyncs_;
            return nullptr;
        }
        tex_bytes_ += bytes_of(e.img);
    }
    const std::uint64_t bytes = static_cast<std::uint64_t>(w) * h * 4;
    GsBuffer* buf;
    std::uint64_t off;
    std::uint8_t* dst = stage(bytes, buf, off);
    if (dst == nullptr) {
        free_texture(e.img);
        return nullptr;
    }
    std::memcpy(dst, px, bytes);
    dev_->upload_texture(e.img, buf, off);
    e.last = serial_;
    ++st_tex_up_;
    return texs_.emplace(key, e).first->second.img;
}

// A mipmapped primitive's levels in one image: the first (mip_lo's) at the left, the next ones to its right, stacked
// (gs_main.glsl's texel_mip). Keyed by the levels' decodes; replaced ones age out (reclaim_textures).
GsImage* GsCore::mip_atlas(const gs::Primitive& p, std::uint32_t& w, std::uint32_t& h, const gs::TexImage* base) {
    const gs::TexImage& t0 = base != nullptr ? *base : *p.tex;
    std::uint64_t key = t0.id;
    for (int i = 0; i < p.mip_n; ++i) {
        if (!p.mip_tex[i]) return nullptr;
        key = key * 0x9e3779b97f4a7c15ull + p.mip_tex[i]->id;
    }
    key |= 1ull << 63;
    const std::uint32_t bw = static_cast<std::uint32_t>(t0.w), bh = static_cast<std::uint32_t>(t0.h);
    std::uint32_t right = 0, col = 0;
    for (int i = 1; i <= p.mip_n; ++i) {
        right = std::max(right, std::max(bw >> i, 1u));
        col += std::max(bh >> i, 1u);
    }
    w = bw + right;
    h = std::max(bh, col);
    static const bool by_id = [] {  // (testing, RAC2_MRP_ATLAS_BY_ID=1: an atlas by its decodes only, as before)
        const char* e = std::getenv(RAC_ENV("MRP_ATLAS_BY_ID"));
        return e != nullptr && std::atoi(e) != 0;
    }();
    if (by_id) {
        auto it = texs_.find(key);
        if (it != texs_.end()) {
            it->second.last = serial_;
            return it->second.img;
        }
    } else if (auto al = atlas_alias_.find(key); al != atlas_alias_.end()) {
        auto it = texs_.find(al->second);
        if (it != texs_.end()) {
            it->second.last = serial_;
            it->second.dead = false;
            return it->second.img;
        }
        atlas_alias_.erase(al);
    }
    // (its levels' texels: an atlas of the same content made from other decodes is this one)
    std::uint64_t ck = 0xcbf29ce484222325ull ^ (static_cast<std::uint64_t>(w) << 32 | h);
    auto mix = [&ck](const gs::TexImage& t) {
        for (std::uint32_t v : t.display()) ck = (ck ^ v) * 0x100000001b3ull;
        ck = (ck ^ static_cast<std::uint64_t>(t.w) << 20 ^ static_cast<std::uint64_t>(t.h)) * 0x9e3779b97f4a7c15ull;
    };
    if (!by_id) {
        mix(t0);
        for (int i = 0; i < p.mip_n; ++i) mix(*p.mip_tex[i]);
    }
    ck = (ck >> 2) | 1ull << 62 | 1ull << 63;
    if (by_id) ck = key;
    if (atlas_alias_.size() > 65536) atlas_alias_.clear();
    if (!by_id) atlas_alias_[key] = ck;
    if (auto it = texs_.find(ck); !by_id && it != texs_.end()) {
        ++st_atlas_shared_;
        it->second.last = serial_;
        it->second.dead = false;
        return it->second.img;
    }
    ++st_atlas_made_;
    key = ck;
    // (a level's decode that replaces another: the atlases made from that one are dead -- their images back to the pool once the GPU is
    // done with them, not after 240 vsyncs unused; then this one's noted)
    auto replaced = [&](const gs::TexImage& t) {
        if (t.prev == 0) return;
        auto a = atlas_of_.find(t.prev);
        if (a == atlas_of_.end()) return;
        for (std::uint64_t k : a->second) {
            auto d = texs_.find(k);
            if (d != texs_.end() && !d->second.dead) {
                d->second.dead = true;
                dead_.push_back(k);
            }
        }
        atlas_of_.erase(a);
    };
    if (!by_id) {
        replaced(t0);
        for (int i = 0; i < p.mip_n; ++i) replaced(*p.mip_tex[i]);
    }
    if (atlas_of_.size() > 65536) atlas_of_.clear();  // (stale notes: their atlases age out as before)
    atlas_of_[t0.id].push_back(key);
    for (int i = 0; i < p.mip_n; ++i) atlas_of_[p.mip_tex[i]->id].push_back(key);
    std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * h, 0);
    auto put = [&](const gs::TexImage& t, std::uint32_t x0, std::uint32_t y0, std::uint32_t lw, std::uint32_t lh) {
        if (t.px.size() < static_cast<std::size_t>(t.w) * t.h) return;
        for (std::uint32_t y = 0; y < lh && y < static_cast<std::uint32_t>(t.h); ++y)
            std::memcpy(&px[static_cast<std::size_t>(y0 + y) * w + x0], &t.display()[static_cast<std::size_t>(y) * t.w], std::min<std::uint32_t>(lw, t.w) * 4);
    };
    put(t0, 0, 0, bw, bh);
    std::uint32_t y = 0;
    for (int i = 1; i <= p.mip_n; ++i) {
        const std::uint32_t lw = std::max(bw >> i, 1u), lh = std::max(bh >> i, 1u);
        put(*p.mip_tex[i - 1], bw, y, lw, lh);
        y += lh;
    }
    return new_texture(key, w, h, px.data());
}

#if RAC_GS_GPU_MRP
GsImage* GsCore::mrp_full_texture(const gs::TexImage& t, std::uint32_t& w0, std::uint32_t& h0, std::uint32_t& more, int& mip,
                               const formats::Texture* cls, std::uint64_t cls_id) {
    // (the class's texture: the decode is its mip m, the one of the decode's size -- what the PS2 had in memory)
    int cls_mip = -1;
    if (cls != nullptr)
        for (int m = 0; m < static_cast<int>(cls->mips.size()); ++m)
            if (std::max(static_cast<int>(cls->width >> m), 1) == t.w && std::max(static_cast<int>(cls->height >> m), 1) == t.h) {
                cls_mip = m;
                break;
            }
    const int kind = static_cast<int>((cls_id >> 24) & 1);
    if (cls != nullptr && cls_mip < 0) {
        ++st_cls_tex_[1];
        ++st_cls_kind_[kind][1];
        static const bool check = std::getenv(RAC_ENV("MRP_WORLD_TEX_CHECK")) != nullptr;
        if (check && st_cls_tex_[1] <= 12) {
            int cm = 0;
            std::uint64_t cid = 0;
            const formats::Texture* c = t.px.size() >= static_cast<std::size_t>(t.w) * t.h
                                            ? mrp::texture_asset(mrp::image_hash(t.w, t.h, t.px.data(), static_cast<std::size_t>(t.w) * t.h), cm, cid) : nullptr;
            std::fprintf(stderr, "[mrp-world] a group's class texture %dx%d (id %llx) is no mip of the decode's %dx%d; by content: %s %dx%d mip %d (file %llu, %llu)\n",
                         cls->width, cls->height, static_cast<unsigned long long>(cls_id), t.w, t.h, c != nullptr ? "found" : "none", c != nullptr ? c->width : 0,
                         c != nullptr ? c->height : 0, cm, static_cast<unsigned long long>(cid >> 16), static_cast<unsigned long long>(cid & 0xffff));
        }
    }
    if (cls_mip < 0) cls = nullptr;
    const std::uint64_t hkey = cls != nullptr ? (t.id * 0x9e3779b97f4a7c15ull) ^ cls_id : t.id;
    auto hit = mrp_tex_hits_.find(hkey);
    if (hit == mrp_tex_hits_.end()) {
        MrpTexHit h;
        if (t.w > 0 && t.h > 0 && t.px.size() >= static_cast<std::size_t>(t.w) * t.h) {
            const std::uint64_t k = mrp::image_hash(t.w, t.h, t.px.data(), static_cast<std::size_t>(t.w) * t.h);
            bool same = false;
            if (cls != nullptr) {
                // the class's mip against the decode, texel by texel, at its first sight: a group the game draws with another texture
                // than its class's (Aranos's glass floor) keeps the one found by the decode's content
                same = cls->mips[static_cast<std::size_t>(cls_mip)].size() == static_cast<std::size_t>(t.w) * t.h;
                for (std::size_t i = 0; same && i < static_cast<std::size_t>(t.w) * t.h; ++i)
                    same = cls->palette[cls->mips[static_cast<std::size_t>(cls_mip)][i]] == t.px[i];
                if (!same) {
                    ++st_cls_tex_[3];
                    ++st_cls_kind_[kind][2];
                    static const bool check = std::getenv(RAC_ENV("MRP_WORLD_TEX_CHECK")) != nullptr;
                    if (check && st_cls_tex_[3] <= 8)
                        std::fprintf(stderr, "[mrp-world] a group's class texture (%dx%d, its mip %d) is not the GS's decode\n", cls->width, cls->height, cls_mip);
                }
            }
            if (same) {
                h.tex = cls;
                h.mip = cls_mip;
                h.id = cls_id;
                ++st_cls_tex_[0];
                ++st_cls_kind_[kind][0];
            } else {
                h.tex = mrp::texture_asset(k, h.mip, h.id);
            }
            // the levels above the decode's (what the PS2 did not have in memory) checked: level 0 scaled down to the decode's
            // size must look like it (some exported levels 0 are not the texture's: a moby's crates came out as noise)
            if (h.tex != nullptr && h.mip > 0 && static_cast<std::size_t>(h.mip) < h.tex->mips.size()) {
                const formats::Texture& a = *h.tex;
                const int f = 1 << h.mip, w0 = a.width, h0 = a.height;
                std::uint64_t diff = 0, n = 0;
                for (int y = 0; y < t.h && y * f < h0; ++y)
                    for (int x = 0; x < t.w && x * f < w0; ++x) {
                        std::uint32_t sum[4] = {};
                        int m = 0;
                        for (int yy = 0; yy < f && y * f + yy < h0; ++yy)
                            for (int xx = 0; xx < f && x * f + xx < w0; ++xx) {
                                const std::size_t i = static_cast<std::size_t>(y * f + yy) * w0 + x * f + xx;
                                if (i >= a.mips[0].size()) continue;
                                const std::uint32_t c = a.palette[a.mips[0][i]];
                                for (int ch = 0; ch < 4; ++ch) sum[ch] += (c >> (8 * ch)) & 0xff;
                                ++m;
                            }
                        if (m == 0) continue;
                        const std::uint32_t g = t.px[static_cast<std::size_t>(y) * t.w + x];
                        for (int ch = 0; ch < 3; ++ch) {
                            const int d = static_cast<int>(sum[ch] / m) - static_cast<int>((g >> (8 * ch)) & 0xff);
                            diff += static_cast<std::uint64_t>(d < 0 ? -d : d);
                        }
                        ++n;
                    }
                if (n == 0 || diff > n * 3 * 20) h.first = h.mip;  // (more than 20 a channel on average: not the texture)
                static std::uint64_t checked = 0, refused = 0;
                ++checked;
                if (h.first != 0 && ++refused <= 8)
                    std::fprintf(stderr, "[mrp] a full texture's upper levels refused (%dx%d, the decode its mip %d: %.1f a channel; %llu of %llu)\n", w0, h0,
                                 h.mip, n != 0 ? static_cast<double>(diff) / static_cast<double>(n * 3) : 0.0, static_cast<unsigned long long>(refused),
                                 static_cast<unsigned long long>(checked));
            }
        }
        if (h.tex == nullptr && !mrp::texture_assets_ready()) return nullptr;  // (the index not built yet: asked again later)
        if (mrp_tex_hits_.size() > 200000) mrp_tex_hits_.clear();
        hit = mrp_tex_hits_.emplace(hkey, h).first;
    }
    const MrpTexHit& h = hit->second;
    if (h.tex == nullptr || h.tex->mips.empty()) return nullptr;
    const formats::Texture& a = *h.tex;
    const int b = h.first;  // (the first level drawn)
    mip = h.mip - b;
    w0 = std::max(static_cast<int>(a.width >> b), 1);
    h0 = std::max(static_cast<int>(a.height >> b), 1);
    more = std::min<std::uint32_t>(3, static_cast<std::uint32_t>(std::max(0, static_cast<int>(std::bit_width(std::min(w0, h0))) - 1)));
    const std::uint64_t key = h.id | static_cast<std::uint64_t>(b) << 56 | 3ull << 62;
    if (auto it = texs_.find(key); it != texs_.end()) {
        it->second.last = serial_;
        return it->second.img;
    }
    // level 0 at the left, the next ones to its right, stacked (gs_main.glsl's texel_mip): level 0 through the palette, the
    // next ones made from it (each texel the average of its four: the exported smaller levels are not always the texture's)
    std::uint32_t right = 0, col = 0;
    for (std::uint32_t i = 1; i <= more; ++i) {
        right = std::max(right, std::max(w0 >> i, 1u));
        col += std::max(h0 >> i, 1u);
    }
    const std::uint32_t w = w0 + right, hh = std::max(h0, col);
    std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * hh, 0);
    std::vector<std::uint32_t> lev(static_cast<std::size_t>(w0) * h0, 0), next;
    {
        const std::vector<std::uint8_t>& idx = a.mips[static_cast<std::size_t>(b)];
        for (std::size_t i = 0; i < lev.size() && i < idx.size(); ++i) lev[i] = a.palette[idx[i]];
    }
#ifdef RAC_TEXTURE_PACKS
    // Full-texture assets here store the CLUT in index order. Keep the GS atlas dimensions.
    if (rac::packs::enabled()) {
        std::array<std::uint32_t,256> csm{};
        for (unsigned i = 0; i < 256; ++i)
            csm[(i & 231) | ((i & 8)<<1) | ((i & 16)>>1)] = a.palette[i];
        if (auto img = rac::packs::find(w0, h0, csm, std::span(a.mips).subspan(b)))
            rac::packs::copy(*img, 0, w0, h0, lev.data(), false);
    }
#endif
    std::uint32_t lw = w0, lh = h0, y = 0;
    for (std::uint32_t i = 0; i <= more; ++i) {
        const std::uint32_t x0 = i == 0 ? 0 : w0, y0 = i == 0 ? 0 : y;
        for (std::uint32_t r = 0; r < lh; ++r)
            std::memcpy(&px[static_cast<std::size_t>(y0 + r) * w + x0], &lev[static_cast<std::size_t>(r) * lw], lw * 4);
        if (i > 0) y += lh;
        if (i == more) break;
        const std::uint32_t nw = std::max(lw >> 1, 1u), nh = std::max(lh >> 1, 1u);
        next.assign(static_cast<std::size_t>(nw) * nh, 0);
        for (std::uint32_t r = 0; r < nh; ++r)
            for (std::uint32_t c = 0; c < nw; ++c) {
                std::uint32_t sum[4] = {};
                for (std::uint32_t k = 0; k < 4; ++k) {
                    const std::uint32_t sx = std::min(lw - 1, 2 * c + (k & 1)), sy = std::min(lh - 1, 2 * r + (k >> 1));
                    const std::uint32_t v = lev[static_cast<std::size_t>(sy) * lw + sx];
                    for (int ch = 0; ch < 4; ++ch) sum[ch] += (v >> (8 * ch)) & 0xff;
                }
                next[static_cast<std::size_t>(r) * nw + c] = ((sum[0] + 2) / 4) | ((sum[1] + 2) / 4) << 8 | ((sum[2] + 2) / 4) << 16 | ((sum[3] + 2) / 4) << 24;
            }
        lev.swap(next);
        lw = nw;
        lh = nh;
    }
    return new_texture(key, w, hh, px.data());
}
#endif  // RAC_GS_GPU_MRP
// ---- drawing ----

void GsCore::set_target(Rt* rt, GsImage* depth) {
    if (rt == cur_rt_ && depth == cur_depth_) return;
    flush_batch();
    end_rendering();
    cur_rt_ = rt;
    cur_depth_ = depth;
}

void GsCore::end_rendering() {
    if (!rendering_) return;
    dev_->end_rendering();
    rendering_ = false;
}

void GsCore::ensure_rendering() {
    if (rendering_ || cur_rt_ == nullptr || cur_depth_ == nullptr) return;
    dev_->begin_rendering(cur_rt_->color, cur_depth_);
    if (dev_->passes_on()) dev_->pass_mark(pass_target_key() | pass_kind_ << 58, true);
    rendering_ = true;
}

void GsCore::record(const GsDrawKey& k, const GsBuffer* buf, std::uint32_t first, std::uint32_t count) {
    ensure_rendering();
    if (!rendering_) return;
    if (dev_->passes_on() && dev_->pass_key() != (pass_target_key() | pass_kind_ << 58)) dev_->pass_mark(pass_target_key() | pass_kind_ << 58, true);
    const std::uint32_t* pal = (k.pad >> 2) != 0 ? pals_[(k.pad >> 2) - 1].data() : nullptr;
    if (dev_->draw(k, buf, first, count, pal)) ++st_draws_;
}

void GsCore::flush_batch() {
    if (cov_y1_ >= cov_y0_) {
        std::fill(cov_.begin() + static_cast<std::ptrdiff_t>(cov_y0_) * kCovWords, cov_.begin() + static_cast<std::ptrdiff_t>(cov_y1_ + 1) * kCovWords, 0ull);
        cov_y0_ = INT32_MAX;
        cov_y1_ = -1;
    }
    if (!batch_open_) return;
    batch_open_ = false;
    if (b_indexed_ && b_segs_on_) {  // (RAC2_MRP_TIE_INST: its parts in order, the first key's, then the second's)
        b_segs_on_ = false;
        for (int h = 0; h < (b_two_ ? 2 : 1); ++h) {
            const GsDrawKey& hk = h == 0 ? bk1_ : bk2_;
            GsDrawKey ki = hk;
            ki.pipe |= kGsPipeInst;
            for (const BatchSeg& g : b_segs_)
                if (g.inst == nullptr) {
                    if (g.count != 0) record_indexed(hk, b_buf_, b_ibuf_, g.first, g.count);
                } else {
                    record_instanced(ki, g.inst, g.first, g.count, g.vbase, g.first_inst, g.ninst);
                }
        }
        return;
    }
    if (b_count_ == 0) return;
    if (b_indexed_) {
        record_indexed(bk1_, b_buf_, b_ibuf_, b_first_, b_count_);
        if (b_two_) record_indexed(bk2_, b_buf_, b_ibuf_, b_first_, b_count_);
        return;
    }
    record(bk1_, b_buf_, b_first_, b_count_);
    if (b_two_) record(bk2_, b_buf_, b_first_, b_count_);
}

void GsCore::record_indexed(const GsDrawKey& k, const GsBuffer* vb, const GsBuffer* ib, std::uint32_t first, std::uint32_t count) {
    ensure_rendering();
    if (!rendering_) return;
    if (dev_->passes_on() && dev_->pass_key() != (pass_target_key() | pass_kind_ << 58)) dev_->pass_mark(pass_target_key() | pass_kind_ << 58, true);
    const std::uint32_t* pal = (k.pad >> 2) != 0 ? pals_[(k.pad >> 2) - 1].data() : nullptr;
    if (dev_->draw_indexed(k, vb, ib, first, count, pal)) ++st_draws_, ++st_tie_draws_;
}

// (RAC2_MRP_TIE_INDEXED, 1 by default; 0: as before) the world's ties and shrubs drawn indexed: an instance's group as its distinct
// references and the triangles' indices into them (docs/mrp-world.md, "The ties' and shrubs' GPU pass")
bool GsCore::tie_indexed() const {
    static const bool on = [] {
        const char* e = std::getenv(RAC_ENV("MRP_TIE_INDEXED"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on && dev_->caps().indexed && !tie_verify_;
}

[[maybe_unused]] bool GsCore::tie_inst() const {
    static const bool on = [] {
        const char* e = std::getenv(RAC_ENV("MRP_TIE_INST"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on && !tie_inst_failed_ && dev_->caps().instanced && tie_indexed();
}
#if RAC_GS_GPU_MRP
// the template's refs and indices in tie_iref_ / tie_iidx_ (false: no room, or the buffers could not be made)
bool GsCore::tie_inst_place(const TiePlanRef& pr) {
    if (pr.inst_gen == tie_inst_gen_) return true;
    if (tie_iref_ == nullptr) {
        tie_iref_ = dev_->make_buffer(GsBufferKind::Vertex, kTieIrefBytes);
        tie_iidx_ = tie_iref_ != nullptr ? dev_->make_buffer(GsBufferKind::Index, kTieIidxBytes) : nullptr;
        if (tie_iidx_ == nullptr) {
            tie_inst_failed_ = true;
            return false;
        }
    }
    const std::uint64_t nr = (pr.uref[0].size() + pr.uref[1].size()) * 4, ni = (pr.uidx[0].size() + pr.uidx[1].size()) * 4;
    if (tie_iref_off_ + nr > tie_iref_->size || tie_iidx_off_ + ni > tie_iidx_->size) {
        tie_inst_full_ = true;
        return false;
    }
    for (int f = 0; f < 2; ++f) {
        pr.inst_ref[f] = static_cast<std::uint32_t>(tie_iref_off_ / 4);
        std::memcpy(tie_iref_->ptr + tie_iref_off_, pr.uref[f].data(), pr.uref[f].size() * 4);
        tie_iref_off_ += pr.uref[f].size() * 4;
        pr.inst_idx[f] = static_cast<std::uint32_t>(tie_iidx_off_ / 4);
        std::memcpy(tie_iidx_->ptr + tie_iidx_off_, pr.uidx[f].data(), pr.uidx[f].size() * 4);
        tie_iidx_off_ += pr.uidx[f].size() * 4;
    }
    pr.inst_gen = tie_inst_gen_;
    return true;
}
#endif  // RAC_GS_GPU_MRP
// room for `n` instances' words in the slot's vertex chunk: its buffer and the first word's place (nullptr: none; an open batch
// flushed when the chunk is left)
[[maybe_unused]] std::uint32_t* GsCore::inst_words(std::uint32_t n, GsBuffer*& buf, std::uint32_t& first) {
    Slot& s = slots_[slot_i_];
    const std::uint64_t bytes = static_cast<std::uint64_t>(n) * 4;
    std::uint64_t start = (s.voff + 3) / 4 * 4;
    if (!(s.vi < s.verts.size() && start + bytes <= s.verts[s.vi]->size)) {
        flush_batch();  // (an open batch's refs are in the chunk left)
        if (s.vi < s.verts.size()) ++s.vi;
        s.voff = start = 0;
        if (s.vi == s.verts.size()) {
            GsBuffer* b = chunk(GsBufferKind::Vertex, kChunk);
            if (b == nullptr) return nullptr;
            s.verts.push_back(b);
        }
        if (bytes > s.verts[s.vi]->size) return nullptr;
    }
    buf = s.verts[s.vi];
    first = static_cast<std::uint32_t>(start / 4);
    s.voff = start + bytes;
    return reinterpret_cast<std::uint32_t*>(buf->ptr + start);
}
void GsCore::record_instanced(const GsDrawKey& k, const GsBuffer* inst, std::uint32_t first, std::uint32_t count, std::int32_t vbase, std::uint32_t first_inst,
                              std::uint32_t ninst) {
    ensure_rendering();
    if (!rendering_) return;
    if (dev_->passes_on() && dev_->pass_key() != (pass_target_key() | pass_kind_ << 58)) dev_->pass_mark(pass_target_key() | pass_kind_ << 58, true);
    const std::uint32_t* pal = (k.pad >> 2) != 0 ? pals_[(k.pad >> 2) - 1].data() : nullptr;
    if (dev_->draw_instanced(k, tie_iref_, tie_iidx_, inst, first, count, vbase, first_inst, ninst, pal)) ++st_draws_, ++st_tie_draws_;
}
[[maybe_unused]] void* GsCore::add_units_indexed(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t nv, std::uint32_t ni, std::uint32_t*& idx, std::uint32_t& vbase) {
    Slot& s = slots_[slot_i_];
    constexpr std::uint32_t unit = 8;
    const std::uint64_t vbytes = static_cast<std::uint64_t>(nv) * unit, ibytes = static_cast<std::uint64_t>(ni) * 4;
    if (vbytes + unit > kChunk || ibytes > kChunk) return nullptr;  // (more than a whole chunk: refused, not written past it)
    const bool same = batch_open_ && b_indexed_ && std::memcmp(&bk1_, &k1, sizeof(GsDrawKey)) == 0 && b_two_ == (k2 != nullptr) &&
                      (k2 == nullptr || (std::memcmp(&bk2_, k2, sizeof(GsDrawKey)) == 0 && !two_exact_));
    const std::uint64_t vstart = (s.voff + unit - 1) / unit * unit;
    const bool vroom = s.vi < s.verts.size() && vstart + vbytes <= s.verts[s.vi]->size;
    const bool iroom = s.ii < s.idx.size() && s.ioff + ibytes <= s.idx[s.ii]->size;
    if (!same || !vroom || !iroom) {
        flush_batch();
        if (!vroom) {
            if (s.vi < s.verts.size()) ++s.vi;
            s.voff = 0;
            if (s.vi == s.verts.size()) {
                GsBuffer* b = chunk(GsBufferKind::Vertex, kChunk);
                if (b == nullptr) return nullptr;
                s.verts.push_back(b);
            }
        }
        if (!iroom) {
            if (s.ii < s.idx.size()) ++s.ii;
            s.ioff = 0;
            if (s.ii == s.idx.size()) {
                GsBuffer* b = chunk(GsBufferKind::Index, kChunk);
                if (b == nullptr) return nullptr;
                s.idx.push_back(b);
            }
        }
        batch_open_ = true;
        b_indexed_ = true;
        bk1_ = k1;
        b_two_ = k2 != nullptr;
        if (k2 != nullptr) bk2_ = *k2;
        b_buf_ = s.verts[s.vi];
        b_ibuf_ = s.idx[s.ii];
        b_unit_ = unit;
        b_first_ = static_cast<std::uint32_t>(s.ioff / 4);
        b_count_ = 0;
        b_segs_.clear();
        b_segs_on_ = false;
    } else if (b_buf_ != s.verts[s.vi] || b_ibuf_ != s.idx[s.ii]) {  // (cannot be: the references' buffer of an open batch is the current one)
        return nullptr;
    }
    if (b_segs_on_) {  // (after an instanced part: a range of its own)
        if (b_segs_.empty() || b_segs_.back().inst != nullptr) b_segs_.push_back({nullptr, static_cast<std::uint32_t>(s.ioff / 4), 0, 0, 0, 0});
        b_segs_.back().count += ni;
    }
    s.voff = (s.voff + unit - 1) / unit * unit;
    vbase = static_cast<std::uint32_t>(s.voff / unit);
    auto* v = s.verts[s.vi]->ptr + s.voff;
    s.voff += vbytes;
    idx = reinterpret_cast<std::uint32_t*>(s.idx[s.ii]->ptr + s.ioff);
    s.ioff += ibytes;
    b_count_ += ni;
    return v;
}

// AFAIL's two halves are drawn one after the other for the whole batch: exact while its primitives cover no pixel twice (on the
// GS a pixel failing the test writes no Z, and a later primitive behind it still draws over it). The primitive's pixels (the
// software raster's: centres on whole pixels, the top-left rule, the GS's 1/16 pixel steps) are checked against the batch's
// (mark false: true when one was covered already) or marked (mark true).
bool GsCore::cover(int type, const gs::Vertex* pv, std::size_t nv, int cx0, int cy0, int cx1, int cy1, int zmode, bool mark) {
    cx0 = std::max(cx0 + cov_x_, 0);
    cy0 = std::max(cy0, 0);
    cx1 = std::min(cx1 + cov_x_, static_cast<int>(kCovWords * 64) - 1);
    cy1 = std::min(cy1, static_cast<int>(kRtRows) - 1);
    // zmode: 0 any pixel covered twice counts; 1 (ZTST GEQUAL) / 2 (GREATER): only where the new primitive is behind -- in front,
    // the depth test rejects the failing half's pixels drawn after it, as the GS's order would have it drawn over them
    // a row's span [xs, xe] of a primitive whose Z is zr + zx x: checked (true: a pixel covered already, behind for zmode 1 / 2) or marked
    auto span = [&](int y, int xs, int xe, double zr, double zx) {
        std::uint64_t* row = &cov_[static_cast<std::size_t>(y) * kCovWords];
        const std::size_t zrow = static_cast<std::size_t>(y) * kCovWords * 64;
        for (int wi = xs >> 6; wi <= (xe >> 6); ++wi) {
            const int a = std::max(xs, wi * 64), b = std::min(xe, wi * 64 + 63);
            const std::uint64_t m = (b - a) == 63 ? ~0ull : (((1ull << (b - a + 1)) - 1) << (a & 63));
            std::uint64_t& w = row[wi];
            if (!mark) {
                std::uint64_t hit = w & m;
                if (hit == 0) continue;
                if (zmode == 0) return true;
                while (hit != 0) {
                    const int x = wi * 64 + __builtin_ctzll(hit);
                    hit &= hit - 1;
                    const double z = zr + zx * static_cast<double>(x);
                    const double cz = cov_z_[zrow + static_cast<std::size_t>(x)];
                    if (zmode == 1 ? z < cz : z <= cz) return true;
                }
            } else {
                // (Z kept only for zmode 1 / 2: a batch's primitives share its key, so its zmode -- a new key empties the coverage)
                if (zmode != 0)
                    for (int x = a; x <= b; ++x) {
                        const double z = zr + zx * static_cast<double>(x);
                        double& cz = cov_z_[zrow + static_cast<std::size_t>(x)];
                        cz = (w >> (x & 63) & 1) != 0 ? std::max(cz, z) : z;
                    }
                w |= m;
            }
        }
        return false;
    };
    if (mark && cov_spans_ok_) {
        cov_spans_ok_ = false;
        for (const CovSpan& c : cov_spans_) span(c.y, c.xs, c.xe, c.zr, c.zx);
        if (cov_spans_y0_ <= cov_spans_y1_) {
            cov_y0_ = std::min(cov_y0_, cov_spans_y0_);
            cov_y1_ = std::max(cov_y1_, cov_spans_y1_);
        }
        return false;
    }
    cov_spans_ok_ = false;
    cov_spans_.clear();
    auto row = [&](int y, int xs, int xe, double zr, double zx) {
        if (!mark) cov_spans_.push_back({y, xs, xe, zr, zx});
        return span(y, xs, xe, zr, zx);
    };
    auto fix = [](float f) { return static_cast<std::int64_t>(std::lround(f * 16.0f)); };
    int x0, y0, x1, y1;
    if (type >= 3 && type <= 5) {
        const std::int64_t mx = cov_x_ * 16, X[3] = {fix(pv[0].x) + mx, fix(pv[1].x) + mx, fix(pv[2].x) + mx}, Y[3] = {fix(pv[0].y), fix(pv[1].y), fix(pv[2].y)};
        const std::int64_t area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
        if (area == 0) return false;
        x0 = std::max(cx0, static_cast<int>((std::min({X[0], X[1], X[2]}) + 15) >> 4));
        x1 = std::min(cx1, static_cast<int>((std::max({X[0], X[1], X[2]}) + 15) >> 4) - 1);
        y0 = std::max(cy0, static_cast<int>((std::min({Y[0], Y[1], Y[2]}) + 15) >> 4));
        y1 = std::min(cy1, static_cast<int>((std::max({Y[0], Y[1], Y[2]}) + 15) >> 4) - 1);
        // edge i -> j (oriented for a positive area): w = dx * (py - ay) - dy * (px - ax) > 0 inside; 0 only on a top or left edge
        std::int64_t edx[3], edy[3];
        bool tl[3];
        const int ei[3] = {1, 2, 0}, ej[3] = {2, 0, 1};
        for (int e = 0; e < 3; ++e) {
            edx[e] = X[ej[e]] - X[ei[e]];
            edy[e] = Y[ej[e]] - Y[ei[e]];
            if (area < 0) edx[e] = -edx[e], edy[e] = -edy[e];
            tl[e] = edy[e] < 0 || (edy[e] == 0 && edx[e] > 0);
        }
        // Z: a plane in the pixels
        const double z0 = static_cast<double>(pv[0].z), dz1 = static_cast<double>(pv[1].z) - z0, dz2 = static_cast<double>(pv[2].z) - z0;
        const double ar = static_cast<double>(area);
        const double zx = (dz1 * static_cast<double>(Y[2] - Y[0]) - dz2 * static_cast<double>(Y[1] - Y[0])) / ar * 16.0;
        const double zy = (dz2 * static_cast<double>(X[1] - X[0]) - dz1 * static_cast<double>(X[2] - X[0])) / ar * 16.0;
        // a row's pixels inside: each edge bounds x (w is linear in x), the span the three bounds leave
        auto fdiv = [](std::int64_t a, std::int64_t b) {  // floor(a / b), b > 0
            const std::int64_t q = a / b;
            return (a % b != 0 && a < 0) ? q - 1 : q;
        };
        for (int y = y0; y <= y1; ++y) {
            const std::int64_t py = static_cast<std::int64_t>(y) * 16;
            std::int64_t xs = x0, xe = x1;
            for (int e = 0; e < 3 && xs <= xe; ++e) {
                // w(x) = A - B x, A = edx (py - ay) + edy ax, B = 16 edy
                const std::int64_t A = edx[e] * (py - Y[ei[e]]) + edy[e] * X[ei[e]], B = 16 * edy[e];
                if (B == 0) {
                    if (!(A > 0 || (A == 0 && tl[e]))) xe = xs - 1;
                } else if (B > 0) {  // x < A / B (x <= on a top-left edge)
                    xe = std::min(xe, tl[e] ? fdiv(A, B) : fdiv(A - 1, B));
                } else {  // x > -A / -B (x >= on a top-left edge)
                    const std::int64_t nb = -B, na = -A;
                    xs = std::max(xs, tl[e] ? -fdiv(-na, nb) : fdiv(na, nb) + 1);
                }
            }
            if (xs > xe) continue;
            if (row(y, static_cast<int>(xs), static_cast<int>(xe), z0 + zy * (static_cast<double>(y) - static_cast<double>(Y[0]) / 16.0) - zx * static_cast<double>(X[0]) / 16.0, zx))
                return true;
        }
    } else {
        const float cm = static_cast<float>(cov_x_), xa = std::min(pv[0].x, pv[nv - 1].x) + cm, xb = std::max(pv[0].x, pv[nv - 1].x) + cm;
        const float ya = std::min(pv[0].y, pv[nv - 1].y), yb = std::max(pv[0].y, pv[nv - 1].y);
        const bool spr = type == 6;  // (lines and points: their box, a pixel wider)
        x0 = std::max(cx0, static_cast<int>(spr ? std::ceil(xa) : std::floor(xa)));
        x1 = std::min(cx1, static_cast<int>(std::ceil(xb)) - (spr ? 1 : 0));
        y0 = std::max(cy0, static_cast<int>(spr ? std::ceil(ya) : std::floor(ya)));
        y1 = std::min(cy1, static_cast<int>(std::ceil(yb)) - (spr ? 1 : 0));
        const double z = spr ? static_cast<double>(pv[nv - 1].z) : 0.0;
        if (!spr) zmode = 0;
        if (x0 <= x1)
            for (int y = y0; y <= y1; ++y)
                if (row(y, x0, x1, z, 0.0)) return true;
    }
    if (!mark) {
        cov_spans_ok_ = true;
        cov_spans_y0_ = y0;
        cov_spans_y1_ = y1;
    }
    if (mark && y0 <= y1) {
        cov_y0_ = std::min(cov_y0_, y0);
        cov_y1_ = std::max(cov_y1_, y1);
    }
    return false;
}

// A texture's alpha: its lowest | highest << 8
std::uint32_t GsCore::alpha_range(const gs::TexImage& t) {
    auto it = arange_.find(t.id);
    if (it != arange_.end()) return it->second;
    if (arange_.size() >= 16384) arange_.clear();
    std::uint32_t lo = 255, hi = 0;
    for (const std::uint32_t c : t.display()) {
        lo = std::min(lo, c >> 24);
        hi = std::max(hi, c >> 24);
    }
    if (t.px.empty()) lo = 0, hi = 255;
    return arange_[t.id] = lo | hi << 8;
}

// Room for `n` vertices of a primitive drawn with `k1` (and `k2`: AFAIL's other half), in the batch.
// (RAC2_MRP_TIE_INST) an instanced draw in the indexed batch of the same keys (a new one if the open one is not), after its parts so far
[[maybe_unused]] bool GsCore::add_instanced(const GsDrawKey& k1, const GsDrawKey* k2, const GsBuffer* inst, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                           std::uint32_t first_inst, std::uint32_t ninst) {
    Slot& s = slots_[slot_i_];
    const bool same = batch_open_ && b_indexed_ && std::memcmp(&bk1_, &k1, sizeof(GsDrawKey)) == 0 && b_two_ == (k2 != nullptr) &&
                      (k2 == nullptr || (std::memcmp(&bk2_, k2, sizeof(GsDrawKey)) == 0 && !two_exact_)) && s.vi < s.verts.size() &&
                      b_buf_ == s.verts[s.vi];
    if (!same) {
        flush_batch();
        if (s.vi >= s.verts.size()) return false;
        batch_open_ = true;
        b_indexed_ = true;
        bk1_ = k1;
        b_two_ = k2 != nullptr;
        if (k2 != nullptr) bk2_ = *k2;
        b_buf_ = s.verts[s.vi];
        b_ibuf_ = s.ii < s.idx.size() ? s.idx[s.ii] : nullptr;
        b_unit_ = 8;
        b_first_ = static_cast<std::uint32_t>(s.ioff / 4);
        b_count_ = 0;
        b_segs_.clear();
    }
    if (!b_segs_on_) {  // (the batch's range so far its first part)
        b_segs_.clear();
        b_segs_.push_back({nullptr, b_first_, b_count_, 0, 0, 0});
        b_segs_on_ = true;
    }
    b_segs_.push_back({inst, first, count, vbase, first_inst, ninst});
    return true;
}
void* GsCore::add_units(const GsDrawKey& k1, const GsDrawKey* k2, std::uint32_t n, std::uint32_t unit) {
    Slot& s = slots_[slot_i_];
    const std::uint64_t bytes = static_cast<std::uint64_t>(n) * unit;
    if (bytes + unit > kChunk) return nullptr;  // (more than a whole chunk: refused, not written past it)
    const bool same = batch_open_ && !b_indexed_ && b_unit_ == unit && std::memcmp(&bk1_, &k1, sizeof(GsDrawKey)) == 0 && b_two_ == (k2 != nullptr) &&
                      (k2 == nullptr || (std::memcmp(&bk2_, k2, sizeof(GsDrawKey)) == 0 && !two_exact_));
    // (a new batch starts at a multiple of its unit: its first vertex)
    const std::uint64_t start = same ? s.voff : (s.voff + unit - 1) / unit * unit;
    const bool room = s.vi < s.verts.size() && start + bytes <= s.verts[s.vi]->size;
    if (!same || !room) {
        if (stats_ && batch_open_) {  // (testing: what broke the batch)
            const GsPush& a = bk1_.push;
            const GsPush& b = k1.push;
            if (!room) ++st_break_[0];
            else if (bk1_.pipe != k1.pipe) ++st_break_[1];
            else if (bk1_.tex != k1.tex) ++st_break_[2];
            else if (std::memcmp(a.tsize, b.tsize, sizeof a.tsize) != 0 || std::memcmp(a.toff, b.toff, sizeof a.toff) != 0) ++st_break_[3];
            else if (std::memcmp(a.region, b.region, sizeof a.region) != 0) ++st_break_[4];
            else if (a.flags != b.flags) ++st_break_[5];
            else if (a.fogcol != b.fogcol || a.blend != b.blend || a.texa != b.texa || std::memcmp(a.target, b.target, sizeof a.target) != 0) ++st_break_[6];
            else if (std::memcmp(&bk1_.sc, &k1.sc, sizeof(GsRect)) != 0) ++st_break_[7];
            else ++st_break_[8];
        }
        flush_batch();
        if (!room) {
            if (s.vi < s.verts.size()) ++s.vi;
            s.voff = 0;
            if (s.vi == s.verts.size()) {
                GsBuffer* b = chunk(GsBufferKind::Vertex, kChunk);
                if (b == nullptr) return nullptr;
                s.verts.push_back(b);
            }
        }
        batch_open_ = true;
        b_indexed_ = false;
        bk1_ = k1;
        b_two_ = k2 != nullptr;
        if (k2 != nullptr) bk2_ = *k2;
        b_buf_ = s.verts[s.vi];
        b_unit_ = unit;
        s.voff = (s.voff + unit - 1) / unit * unit;
        b_first_ = static_cast<std::uint32_t>(s.voff / unit);
        b_count_ = 0;
    }
    auto* v = s.verts[s.vi]->ptr + s.voff;
    s.voff += bytes;
    b_count_ += n;
    return v;
}

// (RAC2_MRP_TIE_INDEXED) one instance's group: its distinct references (record `ib`) and the triangles' indices into them; false: no room
[[maybe_unused]] static bool tie_put_indexed(std::uint8_t* ob, std::uint32_t* ix, std::uint32_t vbase, std::uint32_t ib, const std::uint32_t* ur, std::uint32_t nu,
                            const std::uint32_t* ui, std::uint32_t ni) {
    if (ob == nullptr) return false;
    const __m128i vib = _mm_set1_epi32(static_cast<int>(ib));
    std::uint32_t i = 0;
    for (; i + 4 <= nu; i += 4, ob += 32) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ur + i));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(ob), _mm_unpacklo_epi32(vib, v));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(ob + 16), _mm_unpackhi_epi32(vib, v));
    }
    for (; i < nu; ++i, ob += 8) {
        const std::uint32_t r[2] = {ib, ur[i]};
        std::memcpy(ob, r, 8);
    }
    const __m128i vb = _mm_set1_epi32(static_cast<int>(vbase));
    std::uint32_t j = 0;
    for (; j + 4 <= ni; j += 4)
        _mm_storeu_si128(reinterpret_cast<__m128i*>(ix + j), _mm_add_epi32(vb, _mm_loadu_si128(reinterpret_cast<const __m128i*>(ui + j))));
    for (; j < ni; ++j) ix[j] = vbase + ui[j];
    return true;
}

#if RAC_GS_GPU_MRP
void GsCore::draw_tie_cpu(gs::Gs& gs, const gs::Primitive& p) {
    thread_local gs::Primitive t;
    t.type = 3;
    t.st = p.st;
    t.tex = p.tex;
    t.mip_lo = p.mip_lo;
    t.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        t.mip_tex0[l] = p.mip_tex0[l];
        t.mip_tex[l] = p.mip_tex[l];
    }
    t.vu = p.vu;
    t.marks = p.marks;  // (the game's: moby, wide, sub, fx -- Hooks::marks)
    t.vu_start = p.vu_start;
    const bool nat_cpu = tie_of(p)->native != nullptr && tie_of(p)->native->skipped;
    if (tie_of(p)->native != nullptr && (nat_cpu || tie_verify_)) {  // (a native moby's chunk with the skinning skipped: its vertices
        // skinned here, as the shader does -- the record's were not written. Otherwise the record's, the reference's: RAC2_MRP_TIE_VERIFY
        // compares the two)
        thread_local mrp::TieDraw nd;
        nd = *tie_of(p);
        mrp::moby_native_cpu(*tie_of(p), nd.mv, nd.col);
        if (tie_verify_ && !nat_cpu) {  // (RAC2_MRP_TIE_VERIFY: against the record's, the CPU reference's)
            const std::size_t n = std::min(nd.col.size(), tie_of(p)->col.size());
            for (std::size_t i = 0; i < n; ++i) {
                ++st_moby_cpu_checked_;
                const bool same = nd.col[i] == tie_of(p)->col[i] && std::memcmp(&nd.mv[i * 8], &tie_of(p)->mv[i * 8], 12) == 0;
                if (!same && st_moby_cpu_bad_++ < 40)
                    std::fprintf(stderr, "[mrp-mobys] a CPU vertex differs (moby %llu part %u of %u, occurrence %zu of %zu%s, start %03x): %d %d %d %08x, the record's %d %d %d %08x\n",
                                 static_cast<unsigned long long>(tie_of(p)->native->skin_serial), tie_of(p)->native->part, tie_of(p)->native->parts, i, n,
                                 tie_of(p)->native->clip ? ", clipping" : "", p.vu_start & 0xfff, static_cast<int>(nd.mv[i * 8]),
                                 static_cast<int>(nd.mv[i * 8 + 1]), static_cast<int>(nd.mv[i * 8 + 2]), nd.col[i], static_cast<int>(tie_of(p)->mv[i * 8]),
                                 static_cast<int>(tie_of(p)->mv[i * 8 + 1]), static_cast<int>(tie_of(p)->mv[i * 8 + 2]), tie_of(p)->col[i]);
            }
        }
        mrp::tie_triangles(nat_cpu ? nd : *tie_of(p), p.group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, t.v);
    } else {
        mrp::tie_triangles(*tie_of(p), p.group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, t.v);
    }
    ++st_tie_cpu_;
    if (!t.v.empty()) draw(gs, t);
    t.tex.reset();
    for (auto& m : t.mip_tex) m.reset();
}
#endif  // RAC_GS_GPU_MRP

#if RAC_GS_GPU_MRP
void GsCore::draw_tfrag_cpu(gs::Gs& gs, const gs::Primitive& p) {
    thread_local gs::Primitive t;
    thread_local std::vector<gs::Vertex> tv;
    thread_local std::vector<std::uint8_t> adc;
    t.type = 3;
    t.st = p.st;
    t.tex = p.tex;
    t.mip_lo = p.mip_lo;
    t.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        t.mip_tex0[l] = p.mip_tex0[l];
        t.mip_tex[l] = p.mip_tex[l];
    }
    t.vu = p.vu;
    t.marks = p.marks;  // (the game's: moby, wide, sub, fx -- Hooks::marks)
    t.vu_start = p.vu_start;
    t.v.clear();
    if (mrp::tfrag_triangles(*tfrag_of(p), p.group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, tv, &adc))
        for (std::size_t i = 0; i < adc.size(); ++i)
            if (adc[i] == 0) t.v.insert(t.v.end(), tv.begin() + static_cast<std::ptrdiff_t>(3 * i), tv.begin() + static_cast<std::ptrdiff_t>(3 * i + 3));
    if (tfrag_ != nullptr) ++tfrag_->st_cpu_;
    if (!t.v.empty()) draw(gs, t);
    t.tex.reset();
    for (auto& m : t.mip_tex) m.reset();
}
#endif  // RAC_GS_GPU_MRP

#if RAC_GS_GPU_MRP
namespace {
// What is worked out from a template's geometry alone goes by its geometry: TieTemplate::geo, the first template that has it, where
// the game's templates tell (else each template its own)
template <class T>
const void* tie_geometry(const T& t) {
    if constexpr (requires { t.geo; }) {
        if (t.geo != nullptr) return t.geo;
    }
    return &t;
}
}  // namespace
std::uint32_t GsCore::tie_base(const mrp::TieTemplate& t) {
    if (t.moby) return 0;  // (a moby chunk's vertices: its record's)
    const bool cache = tie_tpl_cache();
    if (cache && t.draw_base_core == core_id_ && t.draw_base_gen == tie_tpl_gen_) return t.draw_base;
    auto it = tie_bases_.find(tie_geometry(t));
    if (it != tie_bases_.end()) {
        if (cache) t.draw_base_core = core_id_, t.draw_base_gen = tie_tpl_gen_, t.draw_base = it->second;
        return it->second;
    }
    const std::uint64_t bytes = t.verts.size() * 48;
    if (tie_tpl_off_ + bytes > tie_tpl_->size) {
        tie_tpl_full_ = true;
        return UINT32_MAX;
    }
    // (the operands: no denormals, no infinities; the position's w: 1 when it morphs)
    auto* q = reinterpret_cast<std::uint32_t*>(tie_tpl_->ptr + tie_tpl_off_);
    auto op = [](std::uint32_t u) {
        const std::uint32_t e = u & 0x7f800000u;
        return e == 0 ? (u & 0x80000000u) : e == 0x7f800000u ? ((u & 0x80000000u) | 0x7f7fffffu) : u;
    };
    for (const mrp::TieVertex& v : t.verts) {
        for (int c = 0; c < 3; ++c) q[c] = op(v.pos[c]);
        q[3] = v.morph;
        for (int c = 0; c < 3; ++c) q[4 + c] = op(v.delta[c]);
        q[7] = 0;
        for (int c = 0; c < 3; ++c) q[8 + c] = op(v.stq[c]);
        q[11] = 0;
        q += 12;
    }
    const std::uint32_t base = static_cast<std::uint32_t>(tie_tpl_off_ / 16);
    tie_tpl_off_ += bytes;
    tie_bases_.emplace(tie_geometry(t), base);
    if (cache) t.draw_base_core = core_id_, t.draw_base_gen = tie_tpl_gen_, t.draw_base = base;
    return base;
}
#endif  // RAC_GS_GPU_MRP

#if RAC_GS_GPU_MRP
const GsCore::TiePlanRef& GsCore::tie_plan_ref(const mrp::TieTemplate& t) {
    if (tie_tpl_cache() && t.draw_ref_core == core_id_) return *static_cast<const TiePlanRef*>(t.draw_ref);
    auto it = tie_refs_.find(tie_geometry(t));
    if (it != tie_refs_.end()) {
        if (tie_tpl_cache()) t.draw_ref_core = core_id_, t.draw_ref = &it->second;
        return it->second;
    }
    TiePlanRef& pr = tie_refs_[tie_geometry(t)];
    if (tie_tpl_cache()) t.draw_ref_core = core_id_, t.draw_ref = &pr;
    const mrp::TiePlan& pl = t.plan;
    pr.groups.resize(pl.groups.size());
    std::uint32_t total = 0;
    for (std::size_t gi = 0; gi < pl.groups.size(); ++gi) {
        const mrp::TieGroup& g = pl.groups[gi];
        const bool strip = (g.prim & 7) == 4;
        std::uint32_t n = 0;
        for (std::uint32_t si = g.strip_first; si < g.strip_first + g.strip_n; ++si) n += strip ? pl.strips[si].n - 2 : pl.strips[si].n / 3;
        pr.groups[gi] = {3 * total, n};
        total += n;
    }
    pr.vref[0].resize(3 * total);
    pr.vref[1].resize(3 * total);
    std::uint32_t k = 0;
    for (const mrp::TieGroup& g : pl.groups) {
        const bool strip = (g.prim & 7) == 4;
        for (std::uint32_t si = g.strip_first; si < g.strip_first + g.strip_n; ++si) {
            const mrp::TieStrip& sp = pl.strips[si];
            const std::uint16_t* ix = &pl.vidx[sp.first];
            const std::uint32_t ntri = strip ? sp.n - 2 : sp.n / 3;
            for (std::uint32_t tr = 0; tr < ntri; ++tr) {
                const std::uint32_t i = strip ? tr : 3 * tr;
                const std::uint32_t cf = (ix[i + 2] & 0x7fffu) << 16;
                for (std::uint32_t j = 0; j < 3; ++j, ++k) {
                    const std::uint32_t v = ix[i + j];
                    pr.vref[0][k] = v | (v & 0x7fffu) << 16;
                    pr.vref[1][k] = v | cf;
                }
            }
        }
    }
    // (the indexed draws': each group's refs once, the triangles' vertices as indices into them -- tie.vert then runs once a ref, not
    // once a triangle's corner)
    for (int f = 0; f < 2; ++f) {
        pr.uidx[f].resize(3 * total);
        for (TieGroupRef& gr : pr.groups) {
            gr.ufirst[f] = static_cast<std::uint32_t>(pr.uref[f].size());
            std::unordered_map<std::uint32_t, std::uint32_t> at;
            for (std::uint32_t j = 0; j < 3 * gr.n; ++j) {
                const std::uint32_t r = pr.vref[f][gr.first + j];
                auto [it, fresh] = at.try_emplace(r, static_cast<std::uint32_t>(at.size()));
                if (fresh) pr.uref[f].push_back(r);
                pr.uidx[f][gr.first + j] = it->second;
            }
            gr.un[f] = static_cast<std::uint32_t>(at.size());
        }
    }
    return pr;
}
#endif  // RAC_GS_GPU_MRP

#if RAC_GS_GPU_MRP
std::uint32_t GsCore::tie_record(const mrp::TieDraw& d, std::uint32_t base) {
    Slot& s = slots_[slot_i_];
    if (s.tie_serial == d.serial) return s.tie_index;
    if (d.t->moby) {  // (rows, header, offset, ADC's fog, then two quadwords per occurrence, then the colours; lit: the light rows, the
                      // entries)
        const std::size_t n = d.t->nocc;
        // (natively: then two quadwords per occurrence, its slot's geometry; the header's third word bit 30, the fourth quadword
        // the moby's pose (below) and the geometry's places, bit 0 of its w a clipping chunk. Lit on the GPU instead -- caps_.moby_light,
        // a device without the MRP's native mobys --: the same bit, then the light rows and the entries)
        const mrp::MobyNativeChunk* nat = d.native.get();
        // (a clipping chunk drawn from its record's vertices -- moby_direct.h kDirectData at 0x00a: native data without a pose --: its
        // clip scale and its fog's least in quadwords of their own, after the rest; homogeneous, clipped, only with a vertex to clip)
        const mrp::MobyNativeChunk* clip = nat != nullptr && nat->clip ? nat : nullptr;
        if (nat != nullptr && (nat->skin == nullptr || nat->skin->normals == nullptr || nat->geom().size() < n * 8)) nat = nullptr;
        std::uint32_t skin_at = 0;
        if (nat != nullptr) {
            // (the normal table, 128 quadwords, once a slot; the pose once a moby: its 8 light rows, (flat colour, joints, the
            // table's place), its joints' rows)
            const mrp::MobyNativeSkin& k = *nat->skin;
            if (s.moby_normals != k.normals.get()) {
                if (s.tie_off + 128 * 16 > s.tie_inst->size) return UINT32_MAX;
                std::memcpy(s.tie_inst->ptr + s.tie_off, k.normals->data(), 128 * 16);
                s.moby_normals = k.normals.get();
                s.moby_normals_at = static_cast<std::uint32_t>(s.tie_off / 16);
                s.tie_off += 128 * 16;
            }
            auto it = s.moby_skins.find(nat->skin_serial);
            if (it == s.moby_skins.end()) {
                const std::size_t nj = k.joints.size() / 16;
                const std::uint64_t sb = (9 + 4 * nj) * 16;
                if (s.tie_off + sb > s.tie_inst->size) return UINT32_MAX;
                std::uint8_t* q = s.tie_inst->ptr + s.tie_off;
                std::memcpy(q, k.light, 128);
                const std::uint32_t hd[4] = {k.flat, static_cast<std::uint32_t>(nj), s.moby_normals_at, 0};
                std::memcpy(q + 128, hd, 16);
                std::memcpy(q + 144, k.joints.data(), nj * 64);
                skin_at = static_cast<std::uint32_t>(s.tie_off / 16);
                s.moby_skins[nat->skin_serial] = skin_at;
                s.tie_off += sb;
            } else {
                skin_at = it->second;
            }
        }
        const bool lit = nat == nullptr && d.lit != nullptr && caps_.moby_light;
        const std::size_t ne = lit ? d.lit->nrm.size() / 4 : 0;
        const bool clip_own = clip != nullptr && nat == nullptr;  // (then its fog's least after the scale)
        const std::uint64_t bytes = (7 + 2 * n + (n + 3) / 4 + (nat != nullptr ? 1 + 2 * n : 0) + (lit ? 8 + ne : 0) + (clip_own ? 2 : 0)) * 16;
        if (s.tie_off + bytes > s.tie_inst->size || d.mv.size() < n * 8 || d.col.size() < n) return UINT32_MAX;
        const std::vector<std::uint32_t>& col = lit || nat != nullptr ? d.col : mrp::tie_col(d);
        std::uint8_t* q = s.tie_inst->ptr + s.tie_off;
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q), d.m.r0);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 16), d.m.r1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 32), d.m.r2);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 48), d.m.r3c);
        const std::uint32_t index = static_cast<std::uint32_t>(s.tie_off / 16);
        const std::uint32_t geom_at = static_cast<std::uint32_t>(index + 7 + 2 * n + (n + 3) / 4);  // (natively: the geometry; lit: the light rows)
        const std::uint32_t clip_at = static_cast<std::uint32_t>(geom_at + (lit ? 8 + ne : 0));  // (clip_own: the clip scale)
        const std::uint32_t h[8] = {d.num, d.fog, 0x80000000u | (nat != nullptr || lit ? 0x40000000u : 0u), static_cast<std::uint32_t>((index + 7 + 2 * n) * 4),
                                    d.fog_adc, nat != nullptr ? skin_at : lit ? geom_at : 0, nat != nullptr ? geom_at : clip_own ? clip_at : 0,
                                    clip != nullptr ? (clip_own && clip->inside ? 0u : 1u) | (clip_own && clip->fog_vertex ? 2u : 0u) : 0u};
        std::memcpy(q + 64, h, 16);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 80), d.off);
        std::memcpy(q + 96, h + 4, 16);
        copy_wc(q + 112, d.mv.data(), n * 32);
        copy_wc(q + 112 + n * 32, col.data(), n * 4);
        if (nat != nullptr) {
            // (the geometry's first quadword: a clipping chunk's clip scale; then two quadwords an occurrence)
            std::memcpy(s.tie_inst->ptr + std::size_t{geom_at} * 16, nat->clip_scale, 16);
            copy_wc(s.tie_inst->ptr + std::size_t{geom_at} * 16 + 16, nat->geom().data(), n * 32);
            ++st_moby_native_;
        }
        if (lit) {
            std::uint8_t* l = s.tie_inst->ptr + static_cast<std::uint64_t>(geom_at) * 16;
            std::memcpy(l, d.lit->light, 128);
            std::memcpy(l + 128, d.lit->nrm.data(), ne * 16);
        }
        if (clip_own) {
            const std::uint32_t least[4] = {clip->fog_least, 0, 0, 0};
            std::memcpy(s.tie_inst->ptr + std::size_t{clip_at} * 16, clip->clip_scale, 16);
            std::memcpy(s.tie_inst->ptr + std::size_t{clip_at} * 16 + 16, least, 16);
        }
        s.tie_off += bytes;
        s.tie_serial = d.serial;
        s.tie_index = index;
        return index;
    }
    const std::uint64_t bytes = (5 + (d.col.size() + 3) / 4) * 16;
    if (s.tie_off + bytes > s.tie_inst->size) return UINT32_MAX;
    std::uint8_t* q = s.tie_inst->ptr + s.tie_off;
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q), d.m.r0);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 16), d.m.r1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 32), d.m.r2);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 48), d.m.r3c);
    const std::uint32_t index = static_cast<std::uint32_t>(s.tie_off / 16);
    const std::uint32_t h[4] = {d.factor, d.fog, base, (index + 5) * 4};
    std::memcpy(q + 64, h, 16);
    copy_wc(q + 80, d.col.data(), d.col.size() * 4);
    s.tie_off += bytes;
    s.tie_serial = d.serial;
    s.tie_index = index;
    return index;
}
#endif  // RAC_GS_GPU_MRP

#if RAC_GS_GPU_MRP
// (testing, RAC2_MRP_TIE_VERIFY=1) the slot's tie vertices as tie.vert worked them out against those expected (the GPU done)
void GsCore::tie_check(Slot& s) {
    const auto* c = reinterpret_cast<const std::uint32_t*>(s.tie_chk->ptr);
    for (std::size_t i = 0; i < s.tie_expect.size(); ++i) {
        const gs::Vertex& v = s.tie_expect[i];
        const std::uint32_t* g = c + i * 8;
        std::uint32_t xb, yb, sb, tb, qb;
        std::memcpy(&xb, &v.x, 4);
        std::memcpy(&yb, &v.y, 4);
        std::memcpy(&sb, &v.s, 4);
        std::memcpy(&tb, &v.t, 4);
        std::memcpy(&qb, &v.q, 4);
        const std::uint32_t col = v.r | v.g << 8 | v.b << 16 | static_cast<std::uint32_t>(v.a) << 24;
        const bool same = g[0] == xb && g[1] == yb && g[2] == v.z && g[3] == v.fog && g[4] == sb && g[5] == tb && g[6] == qb && g[7] == col;
        ++st_tie_checked_;
        if (!same) {
            if (st_tie_bad_ < 20)
                std::fprintf(stderr, "[mrp-tie] vertex differs: gpu %08x %08x %06x %02x st %08x %08x %08x col %08x; cpu %08x %08x %06x %02x st %08x %08x %08x col %08x\n",
                             g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7], xb, yb, v.z, v.fog, sb, tb, qb, col);
            ++st_tie_bad_;
        }
    }
    if (!s.tie_expect.empty()) {
        static std::uint64_t next = 1;
        if (st_tie_checked_ >= next) {
            std::fprintf(stderr, "[mrp-tie] %llu vertices checked, %llu different; native mobys' made on the CPU: %llu checked, %llu different\n",
                         static_cast<unsigned long long>(st_tie_checked_), static_cast<unsigned long long>(st_tie_bad_),
                         static_cast<unsigned long long>(st_moby_cpu_checked_), static_cast<unsigned long long>(st_moby_cpu_bad_));
            next = st_tie_checked_ * 2;
        }
    }
    s.tie_expect.clear();
}
#endif  // RAC_GS_GPU_MRP

// (the widened view) a primitive that covers the frame to its left or right edge taken into the margin there, into wide_: an
// untextured sprite (a clear, a fade), a frame's pixels by UV (the picture copied, its post-processing: the texels the same steps
// further on, into the source's margin), a flat layer of triangles over the whole frame, a vertical line at the edge moved to the
// margin's. False: drawn as it is (always without extras: no margins)
bool GsCore::stretch(const gs::Primitive& p) {
    if ((p.type != 6 && p.type != 1 && p.type != 3) || p.v.size() < 2) return false;
    const gs::DrawState& s = p.st;
    const std::uint32_t fbw = bits(s.frame, 16, 6), dm = frame_margin(bits(s.frame, 0, 9) * 32, fbw, bits(s.frame, 24, 6));
    if (dm == 0) return false;
    const float m = static_cast<float>(dm), fw = static_cast<float>(fbw * 64);
    if (p.type == 3) {
        // a flat layer of triangles over the whole frame (a texture turning over the picture: Deadlocked's haze, by a 256-pixel
        // frame; Deadlocked's cutscene bars, black, untextured, by depth from the nearest): the vertices on its left and right edges
        // moved to the margins', each triangle's texture carried on
        const bool tme = bits(s.prim, 4, 1) != 0;
        if (p.vu || p.v.size() < 6 || p.v.size() % 3 != 0 || (tme && bits(s.prim, 8, 1) == 0)) return false;
        if (bits(s.test, 17, 2) != 1 && (tme || !flat_layer_over_all(s.test, s.zbuf, static_cast<double>(p.v[0].z)))) return false;
        bool left = false, right = false;
        for (const gs::Vertex& v : p.v) {
            if (!(v.x >= 0.0f && v.x <= fw) || v.z != p.v[0].z) return false;
            left |= v.x == 0.0f;
            right |= v.x == fw;
        }
        if (!left || !right) return false;
        wide_ = p;
        for (std::size_t i = 0; i < p.v.size(); i += 3) {
            const gs::Vertex *a = &p.v[i], *b = a + 1, *c = a + 2;
            const float d = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
            if (d == 0.0f) continue;
            const float du = ((b->u - a->u) * (c->y - a->y) - (c->u - a->u) * (b->y - a->y)) / d;
            const float dv = ((b->v - a->v) * (c->y - a->y) - (c->v - a->v) * (b->y - a->y)) / d;
            for (std::size_t k = i; k < i + 3; ++k) {
                gs::Vertex& v = wide_.v[k];
                const float dx = v.x == 0.0f ? -m : v.x == fw ? m : 0.0f;
                v.x += dx, v.u += dx * du, v.v += dx * dv;
            }
        }
        return true;
    }
    const gs::Vertex &a = p.v[0], &b = p.v[1];
    if (p.type == 1) {
        if (a.x != b.x || !(a.x <= 0.0f || a.x >= fw - 1.0f)) return false;
        const float d = a.x <= 0.0f ? -m : m;
        wide_ = p;
        wide_.v[0].x += d;
        wide_.v[1].x += d;
        return true;
    }
    const std::uint32_t tbw = bits(s.tex0, 14, 6);
    if (bits(s.prim, 4, 1) != 0 && ztex_ == nullptr) {
        if (bits(s.prim, 8, 1) == 0 || tbw == 0 || (1u << std::min(10u, bits(s.tex0, 26, 4))) < tbw * 64) return false;
        if (p.tex != nullptr && (((p.tex->id >> 62) & 1) != 0 || p.tex->absent)) return false;  // (a picture the host made, a level stood in for: its own pixels)
        const Rt* src = rt_at(bits(s.tex0, 0, 14) * 256);
        if (src == nullptr || src->mx == 0 || src->fbw != tbw || !src->gpu_dirty) return false;
    }
    const std::size_t l = a.x <= b.x ? 0 : 1, h = 1 - l;
    const float x0 = p.v[l].x, x1 = p.v[h].x, u0 = p.v[l].u, u1 = p.v[h].u;
    if (!(x1 > x0) || !(x0 <= 0.0f || x1 >= fw - 1.0f)) return false;
    const float du = (u1 - u0) / (x1 - x0);
    wide_ = p;
    if (x0 <= 0.0f) wide_.v[l].x -= m, wide_.v[l].u -= m * du;
    if (x1 >= fw - 1.0f) wide_.v[h].x += m, wide_.v[h].u += m * du;
    return true;
}

// (extras) the Z buffer's middle byte into a frame's alpha, as a game writes it on the GS (Deadlocked's fog on Orxon, its level 8): the
// Z buffer read as Z16 (a Z24 pixel's low half the 8 columns at 16 n), a sprite for each 8 columns drawn into the CT32 frame as CT16, 8
// pixels to the right (its pixels' upper half), FBMSK keeping all but the upper byte. The two layouts are one, so what the sprites do
// together is: alpha = Z >> 8, pixel by pixel. Drawn so at the first of them, from the GPU's depth (the memory has none of it), the others
// skipped. False: not such a sprite, or the device declines (drawn as it is)
bool GsCore::depth_to_alpha(gs::Gs& gs, const gs::Primitive& p) {
    const gs::DrawState& s = p.st;
    const float next = std::exchange(zalpha_x_, -1.0f);
    const std::uint32_t fbw = bits(s.frame, 16, 6);
    if (p.type != 6 || p.v.size() != 2 || bits(s.tex0, 20, 6) != Z16 || bits(s.frame, 24, 6) != CT16 || bits(s.frame, 32, 32) != 0x3fffu ||
        bits(s.prim, 4, 1) == 0 || bits(s.prim, 8, 1) == 0 || bits(s.prim, 6, 1) != 0 || bits(s.tex0, 14, 6) != fbw || bits(s.tex0, 35, 2) != 1 ||
        bits(s.tex0, 34, 1) == 0 || bits(s.test, 0, 1) != 0 || bits(s.test, 14, 1) != 0 || bits(s.test, 17, 2) != 1 || bits(s.zbuf, 32, 1) == 0)
        return false;
    const gs::Vertex &a = p.v[0], &b = p.v[1];
    if (b.x - a.x != 8.0f || a.y != 0.0f || std::floor(a.u) != a.x - 8.0f || std::floor(a.v) != 0.0f || b.u - a.u != 8.0f || b.v - a.v != b.y) return false;
    if (a.x != 8.0f) {
        if (a.x != next) return false;
        zalpha_x_ = a.x + 16.0f;
        return true;
    }
    const auto it = depths_.find(bits(s.tex0, 0, 14));
    if (it == depths_.end() || it->second == nullptr) return false;
    GsImage* d = it->second;
    if (zcopy_ == nullptr || zcopy_->w != d->w || zcopy_->h != d->h) {
        flush_batch();
        end_rendering();
        if (zcopy_ != nullptr) trash(zcopy_);
        if (zvia_ != nullptr) dev_->wait_idle(), destroy_buffer(zvia_);
        zcopy_ = dev_->make_image(GsImageKind::Copy, d->w, d->h);
        zvia_ = dev_->make_buffer(GsBufferKind::Storage, static_cast<std::uint64_t>(d->w) * d->h * 4);
        if (zcopy_ == nullptr || zvia_ == nullptr) {  // (both or neither: the next call makes them again)
            if (zcopy_ != nullptr) trash(zcopy_);
            if (zvia_ != nullptr) destroy_buffer(zvia_);
            zcopy_ = nullptr;
            zvia_ = nullptr;
            return false;
        }
    }
    flush_batch();
    end_rendering();
    if (!ex_->copy_depth(d, zcopy_, zvia_)) return false;
    gs::Primitive q = p;
    const float w = static_cast<float>(fbw * 64), h = std::floor(b.y / 2.0f);
    q.st.frame = (s.frame & 0x00ffffffull & ~(0x3full << 24)) | (0x00ffffffull << 32);  // (CT32, the alpha alone)
    q.st.scissor = (static_cast<std::uint64_t>(fbw * 64 - 1) << 16) | (static_cast<std::uint64_t>(std::max(h - 1.0f, 0.0f)) << 48);
    q.st.clamp = 5;
    q.st.tex1 = 0;
    q.v[0].x = q.v[0].y = q.v[0].u = q.v[0].v = 0.0f;
    q.v[1].x = q.v[1].u = w;
    q.v[1].y = q.v[1].v = h;
    ztex_ = zcopy_;
    draw(gs, q);
    ztex_ = nullptr;
    zalpha_x_ = 24.0f;
    return true;
}

// (extras, a higher resolution) a sprite from pixel 0 on: pixel 0's own first columns and rows, before its centre, are outside it --
// at the GS's resolution none is --, and keep whatever the memory held (Deadlocked's glow's small frames spread it: a coloured line
// along the picture's left and top edges). wide_ (the sprite, or stretch's) then begins half a pixel earlier. False: nothing to move
bool GsCore::edge(const gs::Primitive& p) {
    if (p.type != 6 || p.v.size() < 2) return false;
    const gs::DrawState& s = p.st;
    if (!is32(bits(s.frame, 24, 6))) return false;  // (16-bit frames and textures left as they are)
    if (bits(s.prim, 4, 1) != 0 && ztex_ == nullptr && (bits(s.prim, 8, 1) == 0 || !is32(bits(s.tex0, 20, 6)))) return false;
    const float m = -static_cast<float>(frame_margin(bits(s.frame, 0, 9) * 32, bits(s.frame, 16, 6), bits(s.frame, 24, 6)));
    const std::size_t l = p.v[0].x <= p.v[1].x ? 0 : 1, t = p.v[0].y <= p.v[1].y ? 0 : 1;
    const float x0 = p.v[l].x, x1 = p.v[1 - l].x, y0 = p.v[t].y, y1 = p.v[1 - t].y;
    const bool ex = x0 > m - 0.5f && x0 <= m && x1 > x0, ey = y0 > -0.5f && y0 <= 0.0f && y1 > y0;
    if (!ex && !ey) return false;
    if (&p != &wide_) wide_ = p;
    if (ex) {
        const float d = x0 - (m - 0.5f);
        wide_.v[l].u -= d * (wide_.v[1 - l].u - wide_.v[l].u) / (x1 - x0);
        wide_.v[l].x -= d;
    }
    if (ey) {
        const float d = y0 + 0.5f;
        wide_.v[t].v -= d * (wide_.v[1 - t].v - wide_.v[t].v) / (y1 - y0);
        wide_.v[t].y -= d;
    }
    return true;
}

void GsCore::draw(gs::Gs& gs, const gs::Primitive& p) {
    if (ex_ != nullptr && !moved_ && !mrp_ && (widen_ > 1.0f || scale_ > 1)) {
        const bool wide = widen_ > 1.0f && (ztex_ != nullptr || bits(p.st.tex0, 20, 6) != Z16) && stretch(p);
        const bool cut = scale_ > 1 && edge(wide ? wide_ : p);
        if (wide || cut) {
            moved_ = true;
            stretched_ = wide && p.type != 3;  // (the triangles' texture wraps as it did)
            draw(gs, wide_);
            moved_ = stretched_ = false;
            return;
        }
    }
    if (ex_ != nullptr && ztex_ == nullptr && !mrp_ && depth_to_alpha(gs, p)) return;
    if (dev_->passes_on()) {
        const PrimMarks pm = hooks().marks(p);  // (RAC2_GPU_PASSES: the primitive's kind, kPassKinds; a primitive drawn from another keeps the other's)
        // (the game's full-screen passes over a frame: sprites the frame's height, 16 strips a pass -- its clear, untextured; blended,
        // untextured; DATE; textured)
        const bool full = p.type == 6 && !p.vu && pm.fx == 0 && !p.clip && p.v.size() == 2 && std::fabs(p.v[1].y - p.v[0].y) >= 400.0f;
        const std::uint64_t kind = full ? (bits(p.st.prim, 4, 1) != 0 ? 15 : bits(p.st.test, 14, 1) != 0 ? 14 : bits(p.st.prim, 6, 1) != 0 ? 13 : 12)
#if RAC_GS_GPU_MRP
                                 : p.type == 9 && tie_of(p) != nullptr && tie_of(p)->t != nullptr ? (tie_of(p)->t->moby ? 2 : 1)
#endif
                         : p.type == 10                                       ? 3
                         : p.clip                                             ? 8
                         : pm.fx != 0                                         ? 5
                         : pm.moby                                            ? 2
                         : p.vu                                               ? 4
                         : p.type == 6                                        ? 7
                         : bits(p.st.test, 14, 1) != 0                        ? 10  // (the EE's: DATE)
                         : bits(p.st.frame, 32, 32) == 0xffffffffu            ? 9   // (its colour masked: the depth only)
                         : bits(p.st.prim, 6, 1) != 0                         ? 11  // (blended)
                                                                              : 6;
        if (pass_depth_ == 0 && kind != pass_kind_) {  // (the batch so far is the kind before's: drawn as such)
            flush_batch();
            pass_kind_ = kind;
        }
        ++pass_depth_;
        draw_inner(gs, p);
        --pass_depth_;
        return;
    }
    draw_inner(gs, p);
}

// The in-place pass (pp_rt_) ended: the pixels its sprites did not cover, the target's as it was (now the copy's image), copied in
void GsCore::pp_end() {
    if (pp_rt_ == nullptr) return;
    Rt& rt = *pp_rt_;
    pp_rt_ = nullptr;
    flush_batch();
    end_rendering();
    const auto W = static_cast<std::int32_t>(rt.color->w);
    const auto H = std::min(static_cast<std::int32_t>(rt.color->h), static_cast<std::int32_t>(std::ceil(static_cast<float>(rt.rows) * rt_sy(rt))) + 2);
    std::vector<GsRect> left{{0, 0, static_cast<std::uint32_t>(W), static_cast<std::uint32_t>(H)}}, next;
    for (const GsRect& c : pp_cov_) {
        next.clear();
        const std::int32_t cx1 = c.x + static_cast<std::int32_t>(c.w), cy1 = c.y + static_cast<std::int32_t>(c.h);
        for (const GsRect& r : left) {
            const std::int32_t rx1 = r.x + static_cast<std::int32_t>(r.w), ry1 = r.y + static_cast<std::int32_t>(r.h);
            if (c.x >= rx1 || cx1 <= r.x || c.y >= ry1 || cy1 <= r.y) {
                next.push_back(r);
                continue;
            }
            const std::int32_t y0 = std::max(r.y, c.y), y1 = std::min(ry1, cy1);
            if (r.y < c.y) next.push_back({r.x, r.y, r.w, static_cast<std::uint32_t>(c.y - r.y)});
            if (ry1 > cy1) next.push_back({r.x, cy1, r.w, static_cast<std::uint32_t>(ry1 - cy1)});
            if (r.x < c.x) next.push_back({r.x, y0, static_cast<std::uint32_t>(c.x - r.x), static_cast<std::uint32_t>(y1 - y0)});
            if (rx1 > cx1) next.push_back({cx1, y0, static_cast<std::uint32_t>(rx1 - cx1), static_cast<std::uint32_t>(y1 - y0)});
        }
        left.swap(next);
    }
    for (const GsRect& r : left) dev_->copy_image(rt.copy, r, rt.color, r.x, r.y);
    rt.copy_valid = false;
    rt.dirty.clear();
    pp_cov_.clear();
}

// (the MRP's 3D drawn with this state: its target's ambient occlusion to be applied)
void GsCore::mrp_ao_owed(MrpTarget& t, const gs::DrawState& s) {
    static const bool ao_env = std::getenv(RAC_ENV("AO")) != nullptr;  // (once: a getenv a primitive was 3 % of this thread)
    t.ao_due = !t.ao_done && (ao_mode_.load(std::memory_order_relaxed) != 0 || ao_env);
    t.ao_cx = 2048.0f - static_cast<float>(bits(s.xyoffset, 0, 16)) / 16.0f;
    t.ao_cy = 2048.0f - static_cast<float>(bits(s.xyoffset, 32, 16)) / 16.0f;
}

// A scene of the game's own (gs_hooks.h's kScene), into the MRP target or the current GS frame
void GsCore::draw_scene(gs::Gs& gs, const gs::Primitive& p) {
    if ((p.group & kLookMark) != 0) return look_mark(p);
    SceneTarget t;
    t.device = dev_->scene_device();
    if (t.device == nullptr) return;
    const gs::DrawState& s = p.st;
    const std::uint32_t fbp = bits(s.frame, 0, 9) * 32, fbw = bits(s.frame, 16, 6), fpsm = bits(s.frame, 24, 6);
    const std::uint32_t x0 = bits(s.scissor, 0, 11), y0 = bits(s.scissor, 32, 11);
    const std::uint32_t x1 = std::min(bits(s.scissor, 16, 11) + 1, fbw * 64), y1 = std::min(bits(s.scissor, 48, 11) + 1, kRtRows);
    const bool frame = !mrp_ && ex_ != nullptr && ex_->scene_frame();
    Rt* rt = nullptr;
    if ((mrp_ || frame) && x0 < x1 && y0 < y1 && (is32(fpsm) || is16(fpsm))) rt = target(gs, fbp, fbw, fpsm, y1);
    if (mrp_ && rt != nullptr) {
        mrp_3d_fbps_.insert(fbp);
        rt->ui_source = false;
        rt = mrp_target(*rt, false);
    }
    flush_batch();
    end_rendering();
    GsImage* depth = nullptr;
    if (frame && rt != nullptr) {
        depth = depth_for(bits(s.zbuf, 0, 9) * 32, rt->color->w, rt->color->h);
        if (depth == nullptr) rt = nullptr;
    }
    t.slot = slot_i_;
    if (rt != nullptr) {
        t.w = rt->color->w, t.h = rt->color->h;
        t.sx = rt_sx(*rt), t.sy = rt_sy(*rt);
        t.x0 = static_cast<float>(bits(s.xyoffset, 0, 16)) / 16.0f, t.y0 = static_cast<float>(bits(s.xyoffset, 32, 16)) / 16.0f;
        t.view_x = 0.5f * t.sx, t.view_y = 0.5f * t.sy;
        t.view_w = 2 * (2048.0f - t.x0) * t.sx, t.view_h = 2 * (2048.0f - t.y0) * t.sy;
        const auto mx = frame ? rt->mx : 0u;
        const bool full = x0 == 0 && x1 == fbw * 64;
        t.view_w += 2.0f * mx * t.sx;
        t.near_z = frame ? 0.0f : kMrpDepth;
        if (frame) {
            const auto zpsm = bits(s.zbuf, 24, 4);
            t.z_max = zpsm == 0 ? 4294967295.0f : zpsm == 1 ? 16777215.0f : 65535.0f;
        }
        const auto at = [](std::uint32_t v, float k, std::uint32_t most) { return std::min(static_cast<std::uint32_t>(std::lround(static_cast<float>(v) * k)), most); };
        const std::uint32_t cx = at(full ? 0 : mx + x0, t.sx, t.w), cy = at(y0, t.sy, t.h);
        t.clip_x = static_cast<std::int32_t>(cx), t.clip_y = static_cast<std::int32_t>(cy);
        t.clip_w = at(x1 + (full ? 2 * mx : mx), t.sx, t.w) - cx, t.clip_h = at(y1, t.sy, t.h) - cy;
    }
    hooks().scene_prepare(p.group, t);
    if (double a = 0, b = 0; hooks().scene_z(p.group, a, b) && std::isfinite(a) && std::isfinite(b) && b > 0) {
        mrp_za_ = a, mrp_zb_ = b, mrp_zfit_ = true;
        std::fill(std::begin(mrp_fit_), std::end(mrp_fit_), 0.0);  // (the few vertices of the ground the game still sends say no better)
    }
    if (rt == nullptr || t.clip_w == 0 || t.clip_h == 0 || !(t.view_w > 0 && t.view_h > 0)) return;
    if (frame) {
        set_target(rt, depth);
        if (rt->pend_hi > rt->pend_lo) apply_pending(gs, *rt);
    } else {
        MrpTarget& mt = mrp_targets_[fbp];
        mrp_ao_owed(mt, s);
        set_target(rt, mt.depth);
    }
    ensure_rendering();
    if (!rendering_) return;
    t.device->set_viewport(t.view_x, t.view_y, t.view_w, t.view_h, 0, 1);
    t.device->set_scissor({t.clip_x, t.clip_y, t.clip_w, t.clip_h});
    hooks().scene_draw(p.group, t);
    end_rendering();  // (the next draw begins it again, its own state with it)
    rt->copy_valid = false;
    rt->a_forget();
    if (!rt->gpu_dirty) rt->gd_lo = y0, rt->gd_hi = y1;
    rt->gpu_dirty = true;
    rt->gd_lo = std::min(rt->gd_lo, y0), rt->gd_hi = std::max(rt->gd_hi, y1);
    if (frame) rt->add_dirty(0, y0, fbw * 64, y1);
    rt->pages_drawn(0, static_cast<int>(y0), static_cast<int>(std::max(1u, rt->fbw) * 64), static_cast<int>(y1));
}

void GsCore::draw_inner(gs::Gs& gs, const gs::Primitive& p) {
    draw_serial_ = serial_;
    if (pp_rt_ != nullptr && (p.type != 6 || std::memcmp(&p.st, &pp_st_, sizeof p.st) != 0)) pp_end();  // (another state: the pass is over)
    if (!mrp_pass_kept_) mrp_pass_rt_ = nullptr;  // (an in-place pass ends at any other draw)
    mrp_pass_kept_ = false;
    if (p.type == kScene) return draw_scene(gs, p);
#if RAC_GS_GPU_MRP
    const bool tie = p.type == 9, tfrag = p.type == 10;
#else
    constexpr bool tie = false, tfrag = false;  // (the MRP's ties and tfrags: RAC_GS_GPU_MRP's; types 9 and 10 not drawn)
#endif
    bool full_tex_drawn = false;  // (the MRP's full texture: its levels the MRP's, the level chosen from the screen)
#if RAC_GS_GPU_MRP
    if (tie) {  // (a tie's strips, the MRP: tie.vert works their vertices out; or their triangles made here)
        if (tie_of(p) == nullptr) return;
        // (a texture inside the target it draws into: its triangles made here -- each sees what the ones before it drew, even
        // while the texels are still clean: the first triangles dirty them. Inside another target: as a run's, the copy all of
        // the texture -- its vertices not known here --, or found by the shader in the frame's copy, or decoded again: exact)
        bool from_rt = false;
        if (tie_gpu_ && bits(p.st.prim, 4, 1) != 0) {
            const Rt* src = rt_at(bits(p.st.tex0, 0, 14) * 256);
            from_rt = src != nullptr && src->fbp == bits(p.st.frame, 0, 9) * 32;
        }
        if (p.n > 1 && (!tie_gpu_ || from_rt || tie_verify_ || tie_base(*tie_of(p)->t) == UINT32_MAX)) {
            // (a batch, gs::Gs::tie_draw_batch, drawn otherwise than by tie.vert's batch loop: as its instances one by one)
            gs::Primitive one = p;
            for (std::uint32_t bi = 0; bi < p.n; ++bi) {
                tie_one(one, p, tie_of(p)->batch[p.b0 + bi]);
                draw_inner(gs, one);
            }
            return;
        }
        if (!tie_gpu_ || from_rt || tie_base(*tie_of(p)->t) == UINT32_MAX) {
            ++st_tie_why_[tie_gpu_ && !from_rt ? 1 : 0];
            ++st_tie_cpu_why_[tie_of(p)->t != nullptr && tie_of(p)->t->moby ? 1 : 0][0];
            draw_tie_cpu(gs, p);
            return;
        }
    } else if (tfrag) {  // (a tfrag record's strips, the MRP: mrp_tfrag.comp works their vertices out; or their triangles made here)
        if (tfrag_of(p) == nullptr) return;
        if (tfrag_ == nullptr) {
            draw_tfrag_cpu(gs, p);
            return;
        }
    } else
#endif
    if (p.type > 6 || p.v.empty()) {
        return;
    }
    const gs::DrawState& s = p.st;
    const std::uint32_t fbp = bits(s.frame, 0, 9) * 32, fbw = bits(s.frame, 16, 6), fpsm = bits(s.frame, 24, 6);
    const std::uint32_t fbmsk = bits(s.frame, 32, 32);
    if (fbw == 0 || !(is32(fpsm) || is16(fpsm))) return;
    const bool tme_reg = bits(s.prim, 4, 1) != 0;
    if (tme_reg && p.tex == nullptr && !p.tex_frame) return;
    const std::size_t need = p.type == 0 ? 1 : (p.type == 1 || p.type == 2 || p.type == 6) ? 2 : 3;
    if (p.v.size() < need && !tie && !tfrag) return;
    // a run of triangles of one state (Gs::set_batch_runs): drawn as one, except a texture from a target (the texels its
    // vertices sample decide the copy) -- one by one
    const bool run = p.type == 3 && p.v.size() > 3;
    if (run && tme_reg && !p.clip) {
        // (one by one only when the texture is read from the target being drawn -- each triangle's texels after the triangles before
        // it, through the copy --: read from another target, one copy or read of it serves the whole run. RAC2_MRP_SPLIT_ANY=1: any
        // texture in a target's memory, as before)
        static const bool split_any = std::getenv(RAC_ENV("MRP_SPLIT_ANY")) != nullptr;
        const Rt* src = rt_at(bits(s.tex0, 0, 14) * 256);
        if (src != nullptr && (split_any || src->fbp == bits(s.frame, 0, 9) * 32)) {
            draw_split(gs, p);
            return;
        }
    }
    ++st_prims_;

    // the pixels it may touch: its box inside the scissor (a run: its triangles' with finite coordinates)
    // (the widened view: a scissor as wide as the frame is the margins' too; fmx 0 without extras)
    const int fmx = static_cast<int>(frame_margin(fbp, fbw, fpsm)), fw = static_cast<int>(fbw * 64);
    int sx0 = static_cast<int>(bits(s.scissor, 0, 11)), sx1 = static_cast<int>(bits(s.scissor, 16, 11));
    const int full = fmx != 0 && sx0 == 0 && sx1 >= fw - 1 ? fmx : 0;
    if (full != 0) sx0 = -full, sx1 = fw - 1 + full;
    cov_x_ = fmx;
    const int sy0 = static_cast<int>(bits(s.scissor, 32, 11)), sy1 = static_cast<int>(bits(s.scissor, 48, 11));
    auto finite = [](const gs::Vertex* v, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i)
            if (!std::isfinite(v[i].x) || !std::isfinite(v[i].y)) return false;
        return true;
    };
    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    if (tie || tfrag || p.clip) {  // (anywhere inside the scissor)
        minx = static_cast<float>(sx0), maxx = static_cast<float>(sx1), miny = static_cast<float>(sy0), maxy = static_cast<float>(sy1);
    }
    for (std::size_t t = 0; t + need <= p.v.size() && !p.clip; t += need) {
        if (!finite(&p.v[t], need)) continue;
        for (std::size_t i = t; i < t + need; ++i) {
            minx = std::min(minx, p.v[i].x);
            maxx = std::max(maxx, p.v[i].x);
            miny = std::min(miny, p.v[i].y);
            maxy = std::max(maxy, p.v[i].y);
        }
        if (!run) break;
    }
    if (!(minx <= maxx && miny <= maxy)) return;
    const int bx0 = std::max({sx0, -full, static_cast<int>(std::floor(minx))}), bx1 = std::min({sx1, fw - 1 + full, static_cast<int>(std::ceil(maxx))});
    const int by0 = std::max({sy0, 0, static_cast<int>(std::floor(miny))}), by1 = std::min({sy1, static_cast<int>(kRtRows) - 1, static_cast<int>(std::ceil(maxy))});
    if (bx0 > bx1 || by0 > by1) return;

    Rt* rt = target(gs, fbp, fbw, fpsm, static_cast<std::uint32_t>(by1) + 1);
    if (rt == nullptr || static_cast<int>(rt->mx) != fmx) return;  // (the margin frame_margin promised: always)
    // (the MRP's frame, docs/mrp-frame.md: every primitive of a frame buffer the display shows goes into the MRP's target for it --
    // the 3D (the VU programs' and the records') with its own depth, from Q = 1 / w (a moby's: num / w); the 2D over it, untested)
    if (mrp_ && (tie || p.vu || p.clip)) {
        rt->ui_source = false;
        mrp_3d_fbps_.insert(fbp);
    } else if (mrp_ && native_ui_ && mrp_sx_ > 0 && !rt->ui_source && hooks().starts_ui_pass(p)) {
        rt->ui_source = true;
        ui_seen_ = true;
    }
    const bool mrp_draw = mrp_ && (rt->ui_source || mrp_shown_fbps_.count(fbp) != 0 || mrp_3d_fbps_.count(fbp) != 0);
#if RAC_GS_GPU_MRP
    const bool mrp_moby = tie ? tie_of(p)->t->moby : (p.vu && (vu1::program_hash(p.vu_start >> 12) == kMobyProgram || vu1::program_hash(p.vu_start >> 12) == kMobyClipProgram));
#else
    const bool mrp_moby = p.vu && (vu1::program_hash(p.vu_start >> 12) == kMobyProgram || vu1::program_hash(p.vu_start >> 12) == kMobyClipProgram);
#endif
    const bool mrp_3d = mrp_draw && (tie || p.vu || p.clip);
    // (testing, RAC2_MRP_SKIP2D=<prim>/<fbp>,...: the EE's sprites of that PRIM into that frame buffer (hex) not drawn -- the game's
    // full-screen passes one at a time)
    static const std::vector<std::pair<std::uint32_t, std::uint32_t>> skip2d = [] {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> v;
        const char* e = std::getenv(RAC_ENV("MRP_SKIP2D"));
        for (const char* q = e; q != nullptr && *q != 0;) {
            unsigned a = 0, b = 0;
            if (std::sscanf(q, "%x/%x", &a, &b) == 2) v.emplace_back(a, b);
            q = std::strchr(q, ',');
            if (q != nullptr) ++q;
        }
        return v;
    }();
    if (mrp_draw && !mrp_3d && p.type == 6)
        for (const auto& [sp, sf] : skip2d)
            if (bits(s.prim, 0, 11) == sp && fbp == sf) return;
    if (mrp_draw) {
        rt = mrp_target(*rt, !mrp_3d && bits(s.prim, 6, 1) != 0);  // (PRIM.ABE: blended over what the frame holds)
        if (rt == nullptr) return;
        ++st_mrp_draws_;
        // (the ambient occlusion: due once the 3D is drawn, applied before the first primitive that is not the 3D's -- the EE's 3D
        // tested against its depth, the water, the effects, still the 3D's)
        MrpTarget& mt = mrp_targets_[fbp];
        if (mrp_3d) {
            mrp_ao_owed(mt, s);
        } else if ((mt.ao_due || mt.look_due) && !(bits(s.test, 16, 1) != 0 && (bits(s.test, 17, 2) >= 2 || bits(s.zbuf, 32, 1) == 0))) {
            mrp_look(mt);
        }
#if RAC_GS_GPU_MRP
        if (tie && tie_of(p)->t->moby && tie_of(p)->num != 0) {
            float n;
            std::memcpy(&n, &tie_of(p)->num, 4);
            if (std::isfinite(n) && n != 0.0f) mrp_num_ = n;
        }
#endif
    }
    const std::uint32_t zbp = bits(s.zbuf, 0, 9) * 32, zpsm = bits(s.zbuf, 24, 4);
    const bool zmsk = bits(s.zbuf, 32, 1) != 0;

    GsDrawKey k;
    std::memset(static_cast<void*>(&k), 0, sizeof k);  // (its padding too: keys are compared whole)
    GsPush& pu = k.push;
    pu.target[0] = 2.0f / static_cast<float>(fw + 2 * fmx);
    pu.target[1] = 2.0f * rt_sy(*rt) / static_cast<float>(rt->color->h);  // (2 / the GS rows its image holds: an MRP target's fewer; a GS target's scale is scale_, its sy 0)
    pu.target[2] = zpsm == 0 ? 4294967295.0f : zpsm == 1 ? 16777215.0f : 65535.0f;
    k.tex = dummy_;

    // the texture
    bool cells = false;  // (the MRP's 2D: its triangles' texels each in their own rectangle -- a glyph's quad: below)
    bool cell_vertex = false, crisp_on = false;  // (with cells: the cells in the vertices -- gs_main.glsl's v_cell --; the crisp filter)
    std::uint32_t cell_code = 0;                  // (a sprite's cell, cell_pack: in its vertices' fog with kCellVertex)
    std::uint32_t cell_bits = 0;                  // (kCellVertex, kCrisp: into the push's filter once TEX1's are in)
    const float hud_k = hooks().hud_squeeze();
    float crisp_sx = 1.0f, crisp_sy = 1.0f;  // (the target's pixels a GS pixel: below)
    // (gs_main.glsl's crisp(): a texture the game does not stretch -- at most 1.5 of its 4:3 frame's pixels a texel each way: a bar or
    // a gradient stretched from a few texels keeps the bilinear's ramp --, magnified at least 1.25 times each way in the target)
    auto crisp_scale = [hud_k, &crisp_sx, &crisp_sy](float dx, float dy, float du, float dv) {
        if (!(du > 0.5f && dv > 0.5f)) return false;
        const float gx = dx / du, gy = dy / dv;
        return gx * hud_k <= 1.5f && gy <= 1.5f && gx * crisp_sx >= 1.25f && gy * crisp_sy >= 1.25f;
    };
    std::shared_ptr<const gs::TexImage> redecoded;
    bool fetch = false;  // read from the target being drawn, pixel by pixel
    bool direct = false;  // (the MRP's) read from another target's own image, not its copy
    const gs::TexImage* arange_img = nullptr;  // the texture whose alpha bounds the fragments' (a decode; mipmapped: its levels too)
    bool arange_mip = false;
    if (tme_reg) {
        const std::uint64_t tex0 = s.tex0;
        const std::uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), tpsm = bits(tex0, 20, 6);
        const int tw = 1 << std::min(10u, bits(tex0, 26, 4)), th = 1 << std::min(10u, bits(tex0, 30, 4));
        // (the MRP's sky: its own texture always, p.tex -- the asset's, or the decode of what the game changed --, not a target over its
        // memory: level 22's frame copy is drawn where its sky textures are uploaded)
        // (nor a level stood in for one not loaded -- gs::Gs::set_absent_levels --: its own pixels, whatever TEX0 names)
        const bool absent = p.tex != nullptr && p.tex->absent;
        Rt* src = p.clip || ztex_ != nullptr || absent ? nullptr : mrp_source(rt_at(tbp * 256));
        if (src != nullptr && src->sx > 0)  // (an MRP target read: its ambient occlusion first)
            if (auto at = mrp_targets_.find(src->fbp); at != mrp_targets_.end() && at->second.rt.get() == src) mrp_look(at->second);
        // (a texture the replica left to the frame -- p.tex_frame, rc_gpu.cpp's tex_frame --: read from the target's image even in rows
        // the GPU did not draw, which hold the memory's bytes, mem_)
        // (extras, for now: GS behaviour, docs/gs.md 6.1) a mipmapped primitive with its levels: the GS picks a level per pixel, so
        // its base is read from the memory -- the target's rows downloaded, decoded again (below) -- and the levels put beside it,
        // not the target's copy alone (Deadlocked's tfrags: a base at block 0, in a 24-bit frame, its levels elsewhere)
        bool mip_base = false;
        if (src != nullptr && ex_ != nullptr && !mrp_ && bits(s.tex1, 2, 3) != 0 && bits(s.tex1, 6, 3) >= 2 && bits(s.tex1, 6, 3) <= 5 &&
            bits(s.prim, 8, 1) == 0 && p.mip_n > 0) {
            mip_base = true;
            for (int i = 0; mip_base && i < p.mip_n; ++i) mip_base = p.mip_tex[i] != nullptr;
            if (mip_base) src = nullptr;
        }
        if (src != nullptr && !tex_drawn(gs, *src, tbp, tbw, tpsm, tw, th) && !p.tex_frame) src = nullptr;
        const gs::TexImage* img = p.tex.get();
        bool from_rt = false;
        // (extras: a texture, or its CLUT, over a ghost's pages -- Ghost --: those into the memory first; a decode from it, below)
        bool ghost_read = false;
        // (a texture a target holds, sampled from its image -- src, below --: no read; only a decode from the memory settles)
        auto ghost_texture = [&] {
            if (ghosts_.empty() || ztex_ != nullptr) return;
            const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c;
            const bool t16 = tpsm == CT16 || tpsm == 0xa || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
            const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
            const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
            const std::uint32_t lo = tbp * 256;
            const std::uint32_t hi = lo + ((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr * 8192 +
                                     std::max(ppr, (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192;
            settle_why_ = "a texture";
            if (!absent && settle(gs, lo, hi)) ghost_read = true;
            if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c) {
                const std::uint32_t cb = bits(tex0, 37, 14) * 256;
                settle_why_ = "a CLUT";
                if (settle(gs, cb, cb + 1024)) {
                    ghost_read = true;
                    t8_pal_key_ = {};
                }
            }
            if (ghost_read && !absent) {
                MemLock lock(mem_mu_);
                redecoded = gs.texture_at_kick(tex0, s.texa);
                img = redecoded.get();
            }
        };
        const bool ghost_later = src != nullptr;
        if (!ghost_later) ghost_texture();
        if (ztex_ != nullptr) {  // (extras: depth_to_alpha's draw, the depth's copy its texture: GsPush flags bit 31, the device's)
            from_rt = true;
            k.tex = zcopy_;
            pu.flags |= 1u << 31;
            pu.toff[0] = fmx;
            pu.toff[2] = pu.toff[3] = std::bit_cast<std::int32_t>(static_cast<float>(scale_));
            pu.tsize[0] = tw;
            pu.tsize[1] = th;
        }
        if (src != nullptr) {
            const bool one_page = tw <= 64 && th <= 32;  // (a texture inside one page: TBW does not matter)
            const std::uint32_t cbp = bits(tex0, 37, 14), cpsm = bits(tex0, 51, 4);
            // (extras: T8H too, below)
            Rt* clut_rt = tpsm == 0x13 || (ex_ != nullptr && !mrp_ && tpsm == 0x1b) ? rt_at(cbp * 256) : nullptr;
            // (a CLUT inside a target, in rows the GPU did not draw: the local memory's is current)
            // (a CLUT inside a target, in rows the GPU did not draw or the memory's since -- an upload's, applied: the local memory's
            // is current)
            if (clut_rt != nullptr && clut_rt->gpu_dirty) {
                const std::uint32_t lo = cbp * 256 - clut_rt->lo(), hi = lo + (cpsm == CT32 ? 1024u : 512u);
                const std::uint32_t row_bytes = std::max(1u, clut_rt->fbw) * 8192, pr = clut_rt->page_rows();
                const std::uint32_t y0 = lo / row_bytes * pr, y1 = ((hi - 1) / row_bytes + 1) * pr;
                if (y1 > clut_rt->gd_lo && y0 < clut_rt->gd_hi && clut_rt->pend_hi > clut_rt->pend_lo && y0 >= clut_rt->pend_lo &&
                    y1 <= clut_rt->pend_hi) {
                    flush_batch();
                    end_rendering();
                    apply_pending(gs, *clut_rt);
                }
                if (!clut_rt->gpu_dirty || y1 <= clut_rt->gd_lo || y0 >= clut_rt->gd_hi) clut_rt = nullptr;
            }
            // a 16-bit texture inside a 16-bit frame of the same layout: the frame's copy read with the format's conversion (5 bits a
            // channel, alpha from TEXA by bit 15) -- no download
            const bool sixteen = is16(tpsm) && tpsm == src->psm && (tpsm == CT16 || tpsm == CT16S) && !no_rt16_ &&
                                 (tbw == src->fbw || (tw <= 64 && th <= 64)) && (tbp - src->fbp) % 32 == 0 &&
                                 // (all of it inside the target: rows past it are other memory)
                                 (tbp - src->fbp) / 32 % std::max(1u, src->fbw) * 64 + static_cast<std::uint32_t>(tw) <= std::max(1u, src->fbw) * 64 &&
                                 (tbp - src->fbp) / 32 / std::max(1u, src->fbw) * 64 + static_cast<std::uint32_t>(th) <= src->rows;
            if (sixteen || (is32(tpsm) && is32(src->psm) && (tbw == src->fbw || one_page) && (tbp - src->fbp) % 32 == 0)) {
#if RAC_GS_GPU_MRP
                if (tfrag) {  // (a tfrag group: no vertices here to bound the texels it samples -- its triangles made here)
                    if (tfrag_ != nullptr) ++tfrag_->st_cpu_why_[0];
                    draw_tfrag_cpu(gs, p);
                    return;
                }
                if (tie) {  // (a tie group, the world drawn natively: the same)
                    ++st_tie_cpu_why_[tie_of(p) != nullptr && tie_of(p)->t != nullptr && tie_of(p)->t->moby ? 1 : 0][0];
                    draw_tie_cpu(gs, p);
                    return;
                }
#endif
                from_rt = true;
                const std::uint32_t page = (tbp - src->fbp) / 32;
                const std::uint32_t page_h = sixteen ? 64 : 32;
                {
                    // the texels the primitive may sample (all of the texture when they leave it: a wrap mode then decides)
                    const bool fst_t = bits(s.prim, 8, 1) != 0;
                    float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
                    bool whole = tie;  // (a tie's vertices: tie.vert's)
                    for (std::size_t i = 0; i < p.v.size() && (i < 3 || p.type == 3); ++i) {  // (a run: all its triangles')
                        float u, v;
                        if (fst_t) {
                            u = p.v[i].u;
                            v = p.v[i].v;
                        } else {
                            if (!(p.v[i].q > 0.0f)) { whole = true; break; }
                            u = p.v[i].s / p.v[i].q * static_cast<float>(tw);
                            v = p.v[i].t / p.v[i].q * static_cast<float>(th);
                        }
                        if (!std::isfinite(u) || !std::isfinite(v)) { whole = true; break; }
                        u0 = std::min(u0, u); u1 = std::max(u1, u);
                        v0 = std::min(v0, v); v1 = std::max(v1, v);
                    }
                    int x0 = 0, y0 = 0, x1 = tw, y1 = th;
                    if (!whole && u0 >= 0.0f && v0 >= 0.0f && u1 <= static_cast<float>(tw) && v1 <= static_cast<float>(th)) {
                        x0 = std::max(0, static_cast<int>(std::floor(u0)) - 1);
                        y0 = std::max(0, static_cast<int>(std::floor(v0)) - 1);
                        x1 = std::min(tw, static_cast<int>(std::ceil(u1)) + 1);
                        y1 = std::min(th, static_cast<int>(std::ceil(v1)) + 1);
                    }
                    if (stretched_) x0 = -static_cast<int>(src->mx), x1 = tw + static_cast<int>(src->mx);  // (the widened view: the margins' texels too)
                    const int ox = static_cast<int>(page % std::max(1u, src->fbw) * 64), oy = static_cast<int>(page / std::max(1u, src->fbw) * page_h);
                    // each pixel sampling its own texel (texel = pixel, as an effect that reworks the frame in place): the shader reads
                    // the target's pixel itself -- no copy, and each primitive sees what the previous ones drew there, as on the GS
                    if (src == rt && !sixteen && caps_.fetch && !whole && p.v.size() >= 3) {
                        bool same = true;
                        for (std::size_t i = 0; i < 3 && same; ++i) {
                            const float u = fst_t ? p.v[i].u : p.v[i].s / p.v[i].q * static_cast<float>(tw);
                            const float v = fst_t ? p.v[i].v : p.v[i].t / p.v[i].q * static_cast<float>(th);
                            same = std::fabs(u + static_cast<float>(ox) - p.v[i].x) <= 0.75f && std::fabs(v + static_cast<float>(oy) - p.v[i].y) <= 0.75f;
                        }
                        fetch = same;
                    }
                    if (fetch) ++st_fetches_;
                    // (the MRP's 2D: an in-place pass's strips after the first read the copy made for the first -- on the GS each strip's
                    // edge reads a texel the strip before rewrote: at the window's resolution, seams every strip)
                    const std::uint64_t pass_key = s.tex0 ^ (s.alpha * 0x9e3779b97f4a7c15ull) ^ (s.tex1 << 7) ^ (static_cast<std::uint64_t>(bits(s.prim, 0, 11)) << 52);
                    const bool pass_on = mrp_draw && !mrp_3d && src == rt && !fetch && p.type == 6 && mrp_pass_rt_ == rt && mrp_pass_key_ == pass_key && pp_rt_ != rt;
                    // (the MRP's: a target read by a primitive drawn into another -- the 3D copied onto the shown buffer -- is read from its
                    // own image, made a texture until it is next drawn, not from a copy of it made first: the copy is only for a target that
                    // reads itself. RAC2_MRP_READ_COPY=1: the copy always, testing)
                    static const bool read_copy = [] {
                        const char* e = std::getenv(RAC_ENV("MRP_READ_COPY"));
                        return e != nullptr && std::atoi(e) != 0;
                    }();
                    direct = mrp_draw && src != rt && src->sx > 0 && !fetch && !read_copy && src->color->kind == GsImageKind::MrpTarget;
                    if (direct) {
                        if (!dev_->sampled(src->color) || src->pend_hi > src->pend_lo) {
                            flush_batch();
                            end_rendering();
                            apply_pending(gs, *src);
                            dev_->sample(src->color);
                        }
                    } else if (!fetch && !pass_on) {
                        // (the in-place pass, pp_rt_: a sprite reading its own MRP target a texel a pixel across -- its corners' U its X --,
                        // writing every pixel it covers with no regard for what is there: no blending, no channel masked, no DATE, the
                        // depth and alpha tests writing the colour whatever they decide; the pixels it covers exact, no centre on its edges.
                        // Its strips read the target as the pass began, as pass_on's)
                        static const bool pp_on = [] {
                            const char* e = std::getenv(RAC_ENV("MRP_SELF_PASS"));
                            return e == nullptr || std::atoi(e) != 0;
                        }();
                        const std::uint32_t t_atst = bits(s.test, 1, 3), t_ztst = bits(s.test, 17, 2);
                        bool pp = pp_on && mrp_draw && src == rt && !sixteen && fst_t && p.type == 6 && p.v.size() == 2 && rt->sx > 0 && rt->copy != nullptr &&
                                  rt->copy->kind == GsImageKind::MrpTarget && rt->copy->w == rt->color->w && rt->copy->h == rt->color->h &&
                                  bits(s.prim, 6, 1) == 0 && fbmsk == 0 && bits(s.test, 14, 1) == 0 && (bits(s.test, 16, 1) == 0 || t_ztst == 1) &&
                                  (bits(s.test, 0, 1) == 0 || t_atst == 1 || bits(s.test, 12, 2) == 1) &&
                                  std::fabs(p.v[0].u + static_cast<float>(ox) - p.v[0].x) < 0.01f && std::fabs(p.v[1].u + static_cast<float>(ox) - p.v[1].x) < 0.01f;
                        GsRect cov{};
                        if (pp) {  // (its pixels: their centres from (x + 0.5) times the scale -- gs_vert.glsl's -- to the edge before (x1 + 0.5)'s)
                            const float kx = static_cast<float>(rt->color->w) / static_cast<float>(std::max(1u, rt->fbw) * 64), ky = rt_sy(*rt);
                            auto edge = [&](float e, std::int32_t& out) {
                                const float f = e - 0.5f - std::floor(e - 0.5f);
                                out = static_cast<std::int32_t>(std::ceil(e - 0.5f));
                                return f > 1e-3f && f < 1.0f - 1e-3f;
                            };
                            const float qx0 = std::min(p.v[0].x, p.v[1].x), qx1 = std::max(p.v[0].x, p.v[1].x);
                            const float qy0 = std::min(p.v[0].y, p.v[1].y), qy1 = std::max(p.v[0].y, p.v[1].y);
                            std::int32_t cx0, cx1, cy0, cy1;
                            pp = edge((qx0 + 0.5f) * kx, cx0) && edge((qx1 + 0.5f) * kx, cx1) && edge((qy0 + 0.5f) * ky, cy0) && edge((qy1 + 0.5f) * ky, cy1);
                            // (the scissor's pixels, as the draw's: k.sc below)
                            const float fx = rt_sx(*rt), fy = ky;
                            const auto ix0 = static_cast<std::int32_t>(std::floor(static_cast<float>(std::max(0, sx0)) * fx));
                            const auto iy0 = static_cast<std::int32_t>(std::floor(static_cast<float>(std::max(0, sy0)) * fy));
                            const std::int32_t ix1 = std::min(static_cast<std::int32_t>(rt->color->w), static_cast<std::int32_t>(std::floor(static_cast<float>(std::min(sx1, static_cast<int>(fbw * 64) - 1) + 1) * fx)));
                            const std::int32_t iy1 = std::min(static_cast<std::int32_t>(rt->color->h), static_cast<std::int32_t>(std::floor(static_cast<float>(std::min(sy1, static_cast<int>(kRtRows) - 1) + 1) * fy)));
                            cx0 = std::max(cx0, ix0), cy0 = std::max(cy0, iy0), cx1 = std::min(cx1, ix1), cy1 = std::min(cy1, iy1);
                            if (cx1 > cx0 && cy1 > cy0) cov = {cx0, cy0, static_cast<std::uint32_t>(cx1 - cx0), static_cast<std::uint32_t>(cy1 - cy0)};
                        }
                        if (pp) {
                            if (pp_rt_ != rt) {
                                pp_end();
                                flush_batch();
                                end_rendering();
                                apply_pending(gs, *rt);
                                std::swap(rt->color, rt->copy);
                                dev_->sample(rt->copy);  // (drawn into until now: the pass samples it)
                                rt->copy_valid = true;  // (the copy is the target as it was)
                                rt->dirty.clear();
                                pp_rt_ = rt;
                                pp_st_ = s;
                            }
                            if (cov.w > 0) pp_cov_.push_back(cov);
                        } else {
                            if (pp_rt_ == src) pp_end();
                            refresh_copy(gs, *src, x0 + ox, y0 + oy, x1 + ox, y1 + oy);
                        }
                    }
                    if (mrp_draw && !mrp_3d && src == rt && !fetch && p.type == 6) {
                        mrp_pass_key_ = pass_key;
                        mrp_pass_rt_ = rt;
                        mrp_pass_kept_ = true;
                    }
                    // (the MRP's 2D: a sprite copying one MRP target onto another, a texel a pixel across and a stretch down -- the
                    // 3D's rows onto the display's --: the source drawn that much taller from its next frame on, the copy 1:1)
                    if (mrp_draw && !mrp_3d && src != rt && src->sx > 0 && p.type == 6 && fst_t && p.v.size() >= 2) {
                        const float dx = p.v[1].x - p.v[0].x, dy = p.v[1].y - p.v[0].y;
                        const float rx = dx != 0.0f ? (p.v[1].u - p.v[0].u) / dx : 0.0f, ry = dy != 0.0f ? (p.v[1].v - p.v[0].v) / dy : 0.0f;
                        auto ms = mrp_targets_.find(src->fbp);
                        auto md = mrp_targets_.find(rt->fbp);
                        if (ms != mrp_targets_.end() && md != mrp_targets_.end() && std::fabs(rx - 1.0f) < 0.01f && ry > 0.75f && ry < 0.99f &&
                            std::fabs(dy) >= 128.0f) {
                            const float ky = std::round(md->second.ky / ry * 1000.0f) / 1000.0f;
                            if (ky != ms->second.ky) {
                                std::fprintf(stderr, "[mrp] the buffer at block %x copied onto %x stretched by %.4f: drawn %.3f times taller\n", src->fbp, rt->fbp,
                                             1.0f / ry, ky);
                                ms->second.ky = ky;
                            }
                        }
                    }
                }
                k.tex = fetch || direct ? src->color : src->copy;
                k.pad = fetch ? 1u : 0u;
                pu.toff[0] = static_cast<std::int32_t>(page % std::max(1u, src->fbw) * 64 + src->mx);
                pu.toff[1] = static_cast<std::int32_t>(page / std::max(1u, src->fbw) * page_h);
                pu.toff[2] = std::bit_cast<std::int32_t>(rt_sx(*src));
                pu.toff[3] = std::bit_cast<std::int32_t>(rt_sy(*src));
                if (tpsm == CT24) pu.flags |= 1u << 20;
                if (sixteen) pu.flags |= 1u << 24;
                pu.texa = bits(s.texa, 0, 8) | (bits(s.texa, 15, 1) << 8) | (bits(s.texa, 32, 8) << 16);
                pu.tsize[0] = tw;
                pu.tsize[1] = th;
            } else if (pal_ok_ && tpsm == 0x13 && (is32(src->psm) || (src->psm == CT16 && !no_rt16_)) && (clut_rt == nullptr || !clut_rt->gpu_dirty) &&
                       (cpsm == CT32 || cpsm == CT16 || cpsm == CT16S) && t8_inside(*src, tbp, tbw, tw, th)) {
                // a T8 texture inside a 32-bit or CT16 frame (its bytes the frame's pixels' channels / halves), from any block: the shader
                // finds each texel's byte in the frame's copy and its colour in the CLUT (read from the local memory: the GPU did not draw it),
                // no download
                from_rt = true;
                const bool f16 = src->psm == CT16;
                const std::uint32_t rel = tbp - src->fbp, ppr8 = std::max(1u, tbw / 2), fbw = std::max(1u, src->fbw), page_h = f16 ? 64 : 32;
                const std::uint32_t pages = ((static_cast<std::uint32_t>(th) + 63) / 64 - 1) * ppr8 + (static_cast<std::uint32_t>(tw) + 127) / 128;
                const std::uint32_t first = rel / 32, last = (rel * 256 + pages * 8192 - 1) / 8192;
                refresh_copy(gs, *src, 0, static_cast<int>(first / fbw * page_h), static_cast<int>(fbw * 64), static_cast<int>((last / fbw + 1) * page_h));
                std::array<std::uint32_t, 256>& pal = t8_pal_;
                const std::uint32_t ta0 = bits(s.texa, 0, 8), aem = bits(s.texa, 15, 1), ta1 = bits(s.texa, 32, 8);
                // (the last CLUT kept while the local memory and its key are the same: a frame reads one CLUT for many primitives)
                const std::array<std::uint64_t, 3> pal_key = {gs.generation(), (static_cast<std::uint64_t>(cbp) << 32) | cpsm,
                                                              cpsm == CT32 ? 0 : ta0 | aem << 8 | ta1 << 16 | 1ull << 32};
                const bool pal_same = pal_key == t8_pal_key_;
                t8_pal_key_ = pal_key;
                if (hooks().race_checking() && !pal_same) hooks().race_check(cbp * 256, cbp * 256 + 1024, false, "t8 clut");
                for (std::uint32_t raw = 0; raw < 256 && !pal_same; ++raw) {
                    const std::uint32_t j = (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1), cx = j & 0xf, cy = j >> 4;
                    if (cpsm == CT32) {
                        pal[raw] = gs.read_pixel_untracked(CT32, cbp, 1, cx, cy);
                    } else {
                        const std::uint32_t v = gs.read_pixel_untracked(cpsm, cbp, 1, cx, cy);
                        std::uint32_t a = (v & 0x8000) ? ta1 : ta0;
                        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
                        pal[raw] = ((v & 0x1f) << 3) | (((v >> 5) & 0x1f) << 11) | (((v >> 10) & 0x1f) << 19) | (a << 24);
                    }
                }
                if (pals_.empty() || pals_.back() != pal) pals_.push_back(pal);
                k.tex = src->copy;
                k.pad = static_cast<std::uint32_t>(pals_.size()) << 2;
                pu.flags |= 1u << 21;
                if (f16) pu.flags |= 1u << 25;
                pu.t8 = ppr8 | (fbw << 8) | (rel << 16);
                pu.toff[0] = static_cast<std::int32_t>(src->mx);
                pu.toff[2] = std::bit_cast<std::int32_t>(rt_sx(*src));
                pu.toff[3] = std::bit_cast<std::int32_t>(rt_sy(*src));
                pu.tsize[0] = tw;
                pu.tsize[1] = th;
                ++st_t8_;
            } else if (ex_ != nullptr && !mrp_ && pal_ok_ && tpsm == 0x1b && src->psm == CT32 && src->gpu_dirty &&
                       (clut_rt == nullptr || !clut_rt->gpu_dirty) && (cpsm == CT32 || cpsm == CT16 || cpsm == CT16S) &&
                       (tbw == src->fbw || (tw <= 64 && th <= 32)) && (tbp - src->fbp) % 32 == 0) {
                // (extras, for now: GS behaviour, docs/gs.md 6.1) a T8H texture that is a CT32 frame (its indices the pixels' upper
                // bytes): the frame's copy -- its margins too --, the CLUT as T8's, GsPush flags bit 29; no download
                from_rt = true;
                const std::uint32_t page = (tbp - src->fbp) / 32, fbw = std::max(1u, src->fbw);
                const int ox = static_cast<int>(page % fbw * 64), oy = static_cast<int>(page / fbw * 32);
                refresh_copy(gs, *src, ox, oy, ox + tw, oy + th);
                std::array<std::uint32_t, 256> pal;
                const std::uint32_t ta0 = bits(s.texa, 0, 8), aem = bits(s.texa, 15, 1), ta1 = bits(s.texa, 32, 8);
                for (std::uint32_t raw = 0; raw < 256; ++raw) {
                    const std::uint32_t j = (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1), cx = j & 0xf, cy = j >> 4;
                    if (cpsm == CT32) {
                        pal[raw] = gs.read_pixel_untracked(CT32, cbp, 1, cx, cy);
                    } else {
                        const std::uint32_t v = gs.read_pixel_untracked(cpsm, cbp, 1, cx, cy);
                        std::uint32_t a = (v & 0x8000) ? ta1 : ta0;
                        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
                        pal[raw] = ((v & 0x1f) << 3) | (((v >> 5) & 0x1f) << 11) | (((v >> 10) & 0x1f) << 19) | (a << 24);
                    }
                }
                if (pals_.empty() || pals_.back() != pal) pals_.push_back(pal);
                k.tex = src->copy;
                k.pad = static_cast<std::uint32_t>(pals_.size()) << 2;
                pu.flags |= 1u << 29;
                pu.toff[0] = ox + static_cast<std::int32_t>(src->mx);
                pu.toff[1] = oy;
                pu.toff[2] = std::bit_cast<std::int32_t>(rt_sx(*src));
                pu.toff[3] = std::bit_cast<std::int32_t>(rt_sy(*src));
                pu.tsize[0] = tw;
                pu.tsize[1] = th;
                ++st_t8_;
            } else if (src->gpu_dirty && !(src->psm == CT24 && (tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)) &&
                       !(mrp_ && ((ui_seen_ && src->sx > 0) || mrp_shown_fbps_.count(src->fbp) != 0 || mrp_3d_fbps_.count(src->fbp) != 0))) {
                // (not a frame buffer the MRP draws: the replica's pixels there are not the picture's -- its 3D is the MRP's
                // -- and a download waits for the whole GPU; the local memory's are read as they are)
                // another format: the replica decodes it from the target's pixels (not the 8H / 4HL / 4HH textures inside a 24-bit frame: they
                // live in its upper byte, which the GPU never writes, so the replica's copy is already right)
#if RAC_GS_GPU_MRP
                if (tie) {  // (a download waits for the GPU: a tie's triangles made here, those off the screen dropped before it)
                    ++st_tie_why_[0];
                    draw_tie_cpu(gs, p);
                    return;
                }
#endif
                if (stats_) {
                    static std::set<std::uint64_t> seen;
                    const std::uint64_t key = (static_cast<std::uint64_t>(tbp) << 32) | (tpsm << 24) | (tbw << 16) | (src->psm << 8) | src->fbw;
                    if (seen.insert(key).second)
                        std::fprintf(stderr, "[%s] texture at block %x (psm %x, %u wide, %dx%d) inside the target at block %x (psm %x, %u wide): downloaded (clut %x psm %x%s)\n", tag_, tbp, tpsm,
                                     tbw * 64, tw, th, src->fbp, src->psm, src->fbw * 64, cbp, cpsm, clut_rt != nullptr && clut_rt->gpu_dirty ? ", in a drawn target" : "");
                }
                {
                    // only the target's pages the texture lies in (its pages in its own format, from its first block)
                    const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c;
                    const bool t16 = tpsm == CT16 || tpsm == 0xa || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
                    const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
                    const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
                    const std::uint32_t lo = tbp * 256 - src->fbp * 256;
                    const std::uint32_t hi = lo + (((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr + (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192 + 8192;
                    const std::uint32_t sppr = std::max(1u, src->fbw);
                    download(gs, *src, lo / 8192 / sppr * src->page_rows(), (hi / 8192 / sppr + 1) * src->page_rows());
                }
                {
                    MemLock lock(mem_mu_);
                    if (hooks().race_checking()) race_tex(tex0, "redecode");
                    redecoded = gs.texture_at_kick(tex0, s.texa);
                }
                img = redecoded.get();
            }
        }
        if (ghost_later && !from_rt) ghost_texture();  // (a target there, not sampled as such: the memory's decode)
        if (p.tex_frame && !from_rt && redecoded == nullptr) {
            // (left to a frame this side does not hold as such -- a target its GS stage knew of and this one never made, or made in
            // another format: decoded here, a read of the memory the GS stage did not keep for it)
            if (st_frame_decodes_++ < 4)
                std::fprintf(stderr, "[gs-vk] a texture left to the frame decoded at the draw (tex0 %llx, target %s)\n", static_cast<unsigned long long>(tex0),
                             src != nullptr ? "of another layout" : "none");
            MemLock lock(mem_mu_);
            redecoded = gs.texture_at_kick(tex0, s.texa);
            img = redecoded.get();
        }
        if (!from_rt && (redecoded == nullptr || ghost_read) && !absent) {
            // a texture that starts outside the targets but runs into one the GPU drew (a T8 texture over a 16-bit render:
            // its pixels as indices): those rows downloaded first, then decoded again
            const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c;
            const bool t16 = tpsm == CT16 || tpsm == 0xa || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
            const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
            const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
            const std::uint32_t lo = tbp * 256;
            const std::uint32_t hi = lo + ((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr * 8192 +
                                     std::max(ppr, (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192;
            bool any = false;
            for (auto& r : rts_) {
                Rt& rt2 = *r;
                if (!rt2.gpu_dirty || rt2.rows == 0 || rt2.lo() >= hi || rt2.hi() <= lo) continue;
                if (rt2.psm == CT24 && (tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)) continue;  // (the upper byte: never the GPU's)
                const std::uint32_t row_bytes = std::max(1u, rt2.fbw) * 8192, pr = rt2.page_rows();
                std::uint32_t y0 = (std::max(lo, rt2.lo()) - rt2.lo()) / row_bytes * pr;
                std::uint32_t y1 = (std::min(hi, rt2.hi()) - rt2.lo() + row_bytes - 1) / row_bytes * pr;
                if (y1 <= rt2.gd_lo || y0 >= rt2.gd_hi) continue;  // (rows the GPU did not draw)
                // the target's rows the texture's blocks (and its CLUT's) are in, exactly: the page span above also holds
                // blocks a narrow texture does not use
                {
                    const std::uint32_t bwp = t32 ? 8 : t16 || tpsm == 0x13 ? 16 : 32, bhp = t32 || t16 ? 8 : 16;
                    std::uint32_t r0 = 0xffffffffu, r1 = 0;
                    auto note = [&](std::uint32_t a) {
                        if (a < rt2.lo() || a >= rt2.hi()) return;
                        const std::uint32_t r = (a - rt2.lo()) / row_bytes * pr;
                        r0 = std::min(r0, r);
                        r1 = std::max(r1, r + pr);
                    };
                    const std::uint32_t nbx = (static_cast<std::uint32_t>(tw) + bwp - 1) / bwp, nby = (static_cast<std::uint32_t>(th) + bhp - 1) / bhp;
                    for (std::uint32_t by = 0; by < nby; ++by)
                        for (std::uint32_t bx = 0; bx < nbx; ++bx) {
                            const std::uint32_t x = bx * bwp, y = by * bhp;
                            std::uint32_t a;
                            if (t32) a = gs::Gs::addr32(tbp, tbw, x, y);
                            else if (t16) a = gs::Gs::addr16(tbp, tbw, x, y, tpsm == 0xa || tpsm == 0x3a);
                            else if (tpsm == 0x13) a = gs::Gs::addr8(tbp, tbw, x, y);
                            else a = gs::Gs::addr4(tbp, tbw, x, y) >> 1;
                            note(a & ~255u);
                        }
                    if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c) {
                        const std::uint32_t cb = bits(tex0, 37, 14) * 256;
                        for (std::uint32_t k = 0; k < 4; ++k) note(cb + k * 256);
                    }
                    if (r1 <= r0) continue;
                    y0 = std::max(y0, r0);
                    y1 = std::min(y1, r1);
                    if (y1 <= y0) continue;
                    // rows an upload rewrote since (applied now): the memory's
                    if (rt2.pend_hi > rt2.pend_lo && y0 >= rt2.pend_lo && y1 <= rt2.pend_hi) {
                        flush_batch();
                        end_rendering();
                        apply_pending(gs, rt2);
                    }
                    if (!rt2.gpu_dirty || y1 <= rt2.gd_lo || y0 >= rt2.gd_hi) continue;
                }
                if (stats_) {
                    static int n = 0;
                    if (n++ % 50 == 0)
                        std::fprintf(stderr, "[%s] texture at block %x (psm %x, %u wide, %dx%d, clut %x) runs into the target at block %x (psm %x): rows %u..%u downloaded\n", tag_, tbp, tpsm, tbw * 64, tw, th,
                                     bits(tex0, 37, 14), rt2.fbp, rt2.psm, y0, y1);
                }
#if RAC_GS_GPU_MRP
                if (tie) {  // (as above)
                    ++st_tie_why_[0];
                    draw_tie_cpu(gs, p);
                    return;
                }
#endif
                download(gs, rt2, y0, y1);
                any = true;
            }
            if (any) {
                {
                    MemLock lock(mem_mu_);
                    if (hooks().race_checking()) race_tex(tex0, "redecode");
                    redecoded = gs.texture_at_kick(tex0, s.texa);
                }
                img = redecoded.get();
            }
        }
        // mipmapped (TEX1 MXL > 0, MMIN 2..5): the levels the pixels may pick in one image (mip_atlas)
        static const bool no_mip_env = std::getenv(RAC_ENV("NO_MIP")) != nullptr;
        const bool no_mip = no_mip_env || g_tex_detail.load(std::memory_order_relaxed) >= 1;  // (the debug tools' texture detail)
        const std::uint32_t mmin_m = bits(s.tex1, 6, 3), mxl_m = std::min(bits(s.tex1, 2, 3), 3u);
        const bool mipped = !from_rt && !no_mip && img != nullptr && (img == p.tex.get() || (mip_base && img == redecoded.get())) && mxl_m != 0 && mmin_m >= 2 && mmin_m <= 5 && bits(s.prim, 8, 1) == 0;
        bool atlas = false;
        bool full_tex = false;
        std::uint32_t full_tex_more = 0;
        int full_tex_mip = 0;
        if (!from_rt) {
            GsImage* ti = nullptr;
            // (a tfrag group: the levels a whole record's vertices may pick -- its full texture first, the level from the screen)
            const bool full_first = tfrag && mrp_3d && mrp_full();
            if (mipped && p.mip_n > 0 && !full_first) {
                std::uint32_t aw, ah;
                ti = mip_atlas(p, aw, ah, img);
                atlas = ti != nullptr;
            }
            // (the MRP's 3D: the exported texture, every mip, in place of the GS's decode -- a T8 / 8H one with a CT32 CLUT, by
            // its content; not with REGION_REPEAT's masks, nor with UV coordinates)
            std::uint32_t full_w = 0, full_h = 0, full_more = 0;
            int full_mip = 0;
            static const bool no_full = std::getenv(RAC_ENV("MRP_NO_FULL")) != nullptr;  // (testing: the screen's mip without the exported textures)
#if RAC_GS_GPU_MRP
            if (ti == nullptr && img != nullptr && mrp_3d && mrp_assets_ && mrp_full() && !no_full && (tpsm == 0x13 || tpsm == 0x1b) &&
                bits(tex0, 51, 4) == 0 && bits(tex0, 55, 1) == 0 && bits(s.prim, 8, 1) == 0 && bits(s.clamp, 0, 2) != 3 && bits(s.clamp, 2, 2) != 3) {
                // (the world drawn natively: a tie's or shrub's group's texture its class's, world_assets.h)
                std::uint64_t cls_id = 0;
                const formats::Texture* cls = tie && tie_of(p)->t != nullptr && !tie_of(p)->t->moby && mrp::world_native_on() && img == p.tex.get()
                                                  ? mrp::world_group_texture(*tie_of(p)->t, p.group, cls_id) : nullptr;
                ti = mrp_full_texture(*img, full_w, full_h, full_more, full_mip, cls, cls_id);
                if (ti != nullptr) ++st_mrp_full_;
                else ++st_mrp_gs_tex_;
            }
#else
            (void)no_full, (void)full_w, (void)full_h, (void)full_more;
#endif
            if (ti == nullptr && full_first && mipped && p.mip_n > 0) {
                std::uint32_t aw, ah;
                ti = mip_atlas(p, aw, ah, img);
                atlas = ti != nullptr;
            }
            if (ti == nullptr && img != nullptr) ti = texture(*img);
            if (ti == nullptr) return;
            arange_img = img;
            arange_mip = mipped;
            k.tex = ti;
            pu.toff[2] = pu.toff[3] = std::bit_cast<std::int32_t>(1.0f);
            pu.tsize[0] = img->w;
            pu.tsize[1] = img->h;
            if (full_w != 0) {
                pu.tsize[0] = static_cast<std::int32_t>(full_w);
                pu.tsize[1] = static_cast<std::int32_t>(full_h);
                full_tex = true;
                full_tex_drawn = true;
                full_tex_more = full_more;
                full_tex_mip = full_mip;
            }
        }
        pu.tsize[2] = static_cast<std::int32_t>(bits(s.clamp, 0, 2));
        // (the widened view: a frame's pixels stretched into the margins read the source's margins, unwrapped; an index or a decode
        // clamped at the edge)
        if (stretched_) pu.tsize[2] = from_rt && (pu.flags & (1u << 21)) == 0 ? 4 : 1;
        pu.tsize[3] = static_cast<std::int32_t>(bits(s.clamp, 2, 2));
        pu.region[0] = static_cast<std::int32_t>(bits(s.clamp, 4, 10)) << full_tex_mip;
        pu.region[1] = static_cast<std::int32_t>(bits(s.clamp, 14, 10)) << full_tex_mip;
        pu.region[2] = static_cast<std::int32_t>(bits(s.clamp, 24, 10)) << full_tex_mip;
        pu.region[3] = static_cast<std::int32_t>(bits(s.clamp, 34, 10)) << full_tex_mip;
        // (the MRP's 2D, rac1-native's glyph cells, its issue #76: a sprite's texels -- a font's glyph, a HUD element's piece of its
        // atlas -- sampled only inside its own rectangle. The GS drew them 1:1, at its texels' centres; scaled up, the bilinear's outer
        // half texel took in the neighbours' edges in the texture: specks above and under the letters. Not a frame's copy, nor a
        // rectangle that leaves the texture or wraps)
        static const bool no_cells = std::getenv(RAC_ENV("MRP_GLYPH_CELLS")) != nullptr && std::atoi(std::getenv(RAC_ENV("MRP_GLYPH_CELLS"))) == 0;
        cells = mrp_ && mrp_2d_rac1_ && !mrp_3d && !p.vu && !from_rt && !fetch && full_tex_mip == 0 && !no_cells && pu.tsize[2] <= 1 && pu.tsize[3] <= 1;
        // (the cells in the vertices, in the fog's place: not a fogged primitive's; testing, RAC2_MRP_CELL_VERTEX=0: in the draw's state)
        static const bool cell_vertex_env = std::getenv(RAC_ENV("MRP_CELL_VERTEX")) == nullptr || std::atoi(std::getenv(RAC_ENV("MRP_CELL_VERTEX"))) != 0;
        cell_vertex = cells && cell_vertex_env && caps_.cell_vertex && bits(s.prim, 5, 1) == 0;
        // (the crisp magnification, gs_main.glsl's crisp(): the 2D's textures the game does not stretch, magnified by the window
        // (crisp_scale). RAC2_MRP_2D_CRISP=0: the bilinear as the GS's)
        static const bool crisp_env = std::getenv(RAC_ENV("MRP_2D_CRISP")) == nullptr || std::atoi(std::getenv(RAC_ENV("MRP_2D_CRISP"))) != 0;
        const bool native2d = mrp_ && mrp_2d_rac1_ && !mrp_3d && !p.vu && !from_rt && !fetch && full_tex_mip == 0 && caps_.cell_vertex;
        crisp_on = native2d && crisp_env;
        crisp_sx = rt_sx(*rt), crisp_sy = rt_sy(*rt);
        if ((cells || crisp_on) && p.type == 6 && p.v.size() >= 2) {
            const bool fst_c = bits(s.prim, 8, 1) != 0;
            float u[2], v[2];
            bool ok = true;
            for (int i = 0; i < 2 && ok; ++i) {
                if (fst_c) {
                    u[i] = p.v[static_cast<std::size_t>(i)].u, v[i] = p.v[static_cast<std::size_t>(i)].v;
                } else {
                    const float q = p.v[static_cast<std::size_t>(i)].q;
                    ok = q > 0.0f;
                    u[i] = p.v[static_cast<std::size_t>(i)].s / q * static_cast<float>(pu.tsize[0]);
                    v[i] = p.v[static_cast<std::size_t>(i)].t / q * static_cast<float>(pu.tsize[1]);
                }
                ok = ok && std::isfinite(u[i]) && std::isfinite(v[i]);
            }
            if (ok) {
                const int x0 = static_cast<int>(std::floor(std::min(u[0], u[1]) + 0.001f)), x1 = static_cast<int>(std::ceil(std::max(u[0], u[1]) - 0.001f)) - 1;
                const int y0 = static_cast<int>(std::floor(std::min(v[0], v[1]) + 0.001f)), y1 = static_cast<int>(std::ceil(std::max(v[0], v[1]) - 0.001f)) - 1;
                if (cells && x0 >= 0 && y0 >= 0 && x1 >= x0 && y1 >= y0 && x1 < pu.tsize[0] && y1 < pu.tsize[1] && pu.tsize[2] <= 1 && pu.tsize[3] <= 1) {
                    if (cell_vertex && cell_fits(x0, x1, y0, y1)) {  // (in the vertices: the sprites of one state one draw)
                        cell_code = cell_pack(x0, x1, y0, y1);
                        cell_bits |= kCellVertex;
                    } else {
                        pu.tsize[2] = pu.tsize[3] = 2;
                        pu.region[0] = x0, pu.region[1] = x1, pu.region[2] = y0, pu.region[3] = y1;
                    }
                }
                if (crisp_on && crisp_scale(std::fabs(p.v[1].x - p.v[0].x), std::fabs(p.v[1].y - p.v[0].y), std::fabs(u[1] - u[0]), std::fabs(v[1] - v[0])))
                    cell_bits |= kCrisp;
            }
        }
        // (the game's own REGION_CLAMP both ways -- the menus' fonts set it a glyph at a time --: in the vertices as a cell, the same
        // bounds, so that a string of them is one draw too)
        if (native2d && !cells && (cell_bits & kCellVertex) == 0 && cell_vertex_env && bits(s.prim, 5, 1) == 0 && (p.type == 6 || p.type == 3) &&
            pu.tsize[2] == 2 && pu.tsize[3] == 2 && cell_fits(pu.region[0], pu.region[1], pu.region[2], pu.region[3]) && pu.region[1] >= pu.region[0] &&
            pu.region[3] >= pu.region[2]) {
            cell_code = cell_pack(pu.region[0], pu.region[1], pu.region[2], pu.region[3]);
            cell_bits |= kCellVertex;
            pu.tsize[2] = pu.tsize[3] = 0;
            pu.region[0] = pu.region[1] = pu.region[2] = pu.region[3] = 0;
        }
        if (p.type == 3 && bits(s.prim, 8, 1) != 0 && crisp_on) {  // (a run of UV triangles -- a string's glyphs --: every one)
            bool all = p.v.size() >= 3;
            for (std::size_t t = 0; t + 3 <= p.v.size() && all; t += 3) {
                const gs::Vertex* w = &p.v[t];
                float xa = w[0].x, xb = w[0].x, ya = w[0].y, yb = w[0].y, ua = w[0].u, ub = w[0].u, va = w[0].v, vb = w[0].v;
                for (int i = 1; i < 3; ++i) {
                    xa = std::min(xa, w[i].x), xb = std::max(xb, w[i].x), ya = std::min(ya, w[i].y), yb = std::max(yb, w[i].y);
                    ua = std::min(ua, w[i].u), ub = std::max(ub, w[i].u), va = std::min(va, w[i].v), vb = std::max(vb, w[i].v);
                }
                all = crisp_scale(xb - xa, yb - ya, ub - ua, vb - va);
            }
            if (all) cell_bits |= kCrisp;
        }
        pu.flags |= 1u;
        if (bits(s.prim, 8, 1) != 0) pu.flags |= 2u;
        pu.flags |= bits(tex0, 35, 2) << 2;
        if (bits(tex0, 34, 1) != 0) pu.flags |= 16u;
        // TEX1's filters (bilinear; no mipmaps: the base level's filter); not the textures read pixel by pixel (a T8 one
        // inside a frame too: the shader's bilinear reads its four texels through the CLUT, as the GS)
        static const bool nearest_env = std::getenv(RAC_ENV("NEAREST")) != nullptr;
        const bool nearest = nearest_env || g_tex_detail.load(std::memory_order_relaxed) >= 2;
        const std::uint64_t t1 = s.tex1;
        const std::uint32_t mmag = bits(t1, 5, 1), mmin = bits(t1, 6, 3);
        const std::uint32_t min_lin = mmin == 1 || mmin == 4 || mmin == 5 ? 1u : 0u;
        if (!nearest && (mmag | min_lin) != 0 && !fetch)
            pu.filter = 1u | (mmag << 1) | (min_lin << 2) | (bits(t1, 0, 1) << 3) | (bits(t1, 19, 2) << 4) | (bits(t1, 32, 12) << 8);
        if (full_tex) {  // (the MRP's full texture: bilinear, every level, two blended; the level from the screen)
            pu.filter = 1u | 2u | 4u;
            pu.mip = full_tex_more != 0 ? 128u | full_tex_more | 16u | (full_tex_more << 5) : 0u;
        } else if (mipped) {
            pu.mip = 128u | (atlas ? static_cast<std::uint32_t>(p.mip_n & 3) : 0u) | (static_cast<std::uint32_t>(p.mip_lo & 3) << 2) |
                     ((mmin_m == 3 || mmin_m == 5) ? 16u : 0u) | (mxl_m << 5);
            if (pu.filter == 0) pu.filter = (bits(t1, 0, 1) << 3) | (bits(t1, 19, 2) << 4) | (bits(t1, 32, 12) << 8);  // (the LOD's terms)
        }
        pu.filter |= cell_bits;
        // (RAC2_MRP_FRAME_TAPS, 1 by default; 0: as before) a scaled frame's bilinear in gs_main.glsl reads only the taps whose weight is
        // not zero (the game's full-screen copies sample its pixels' centres: one or two of the four)
        static const bool frame_taps = [] {
            const char* e = std::getenv(RAC_ENV("MRP_FRAME_TAPS"));
            return e == nullptr || std::atoi(e) != 0;
        }();
        if (frame_taps && (pu.filter & 1u) != 0) pu.filter |= 1u << 20;
    }
    if (bits(s.prim, 5, 1) != 0) {
        pu.flags |= 32u;
        pu.fogcol = bits(s.fogcol, 0, 24);
    }
    if (bits(s.fba, 0, 1) != 0) pu.flags |= 1u << 19;

    // the alpha test (for the MRP's sky with AFAIL 1 / 3, the depth is already sky_depth and the target is 24-bit: both halves
    // write the same RGB, so one pass without the test draws each shell in triangle order)
    const bool ate = bits(s.test, 0, 1) != 0;
    const std::uint32_t atst = bits(s.test, 1, 3), aref = bits(s.test, 4, 8), afail = bits(s.test, 12, 2);
    static const bool sky_two = std::getenv(RAC_ENV("MRP_SKY_TWO")) != nullptr && std::atoi(std::getenv(RAC_ENV("MRP_SKY_TWO"))) != 0;
    const bool ate_on = ate && atst != 1 && !(p.clip && !sky_two && atst != 0 && (afail == 1 || afail == 3));
    bool two = false;
    if (ate_on) {
        pu.flags |= 64u | (atst << 7) | (aref << 10);
        two = afail != 0;
    }
    // the destination alpha test: the shader reads the target's pixel (local read) and drops those whose alpha's top bit is not DATM
    // (gs_fetch.frag untextured or reading its target; gs_dst.frag with any other texture)
    bool dstread = false;
    if (bits(s.test, 14, 1) != 0) {
        const bool tme_on = (pu.flags & 1u) != 0;
        if (caps_.fetch && fpsm == CT32 && (!tme_on || fetch || caps_.dst_read)) {
            if (fetch) {
                // (the target is the texture already: gs_fetch.frag reads both)
            } else if (!tme_on) {
                fetch = true;
                k.tex = rt->color;
                k.pad |= 1u;
                ++st_fetches_;
            } else {
                dstread = true;
            }
            pu.flags |= (1u << 22) | (bits(s.test, 15, 1) << 23);
        } else if (!warned_date_) {
            warned_date_ = true;
            std::fprintf(stderr, "[%s] DATE (destination alpha test) is not drawn here (psm %x, textured %d)\n", tag_, fpsm, tme_on ? 1 : 0);
        }
    }

    // depth
    const bool zte = bits(s.test, 16, 1) != 0;
    const std::uint32_t ztst = bits(s.test, 17, 2);
    k.cmp = !zte ? kGsAlways
            : ztst == 0 ? kGsNever
            : ztst == 1 ? kGsAlways
            : ztst == 2 ? kGsGreaterOrEqual
                        : kGsGreater;
    k.dwrite = zte && !zmsk ? 1u : 0u;
    // (the MRP's frame) the EE's 3D -- its Z tested, GEQUAL / GREATER --: its Z through the last frame's fit to the MRP's depth;
    // the 2D over the 3D, as drawn
    // (and its Z clears: a Z written, its Z through the fit too)
    const bool mrp_eez = mrp_draw && !mrp_3d && zte && (ztst >= 2 || !zmsk) && mrp_zfit_;
    st_mrp_3d_ += mrp_3d ? 1 : 0;
    st_mrp_eez_ += mrp_eez ? 1 : 0;
    if (mrp_draw && !mrp_3d && !mrp_eez) {
        k.cmp = kGsAlways;
        k.dwrite = 0u;
    }
    // (the MRP's sky: drawn first, untested; the Z it writes -- the EE gives its vertices Z 0 -- as the EE's 3D's goes through the fit, so
    // that what lies past the far plane (Z below 0) stays behind it, as on the GS)
    float sky_depth = 0.0f;
    if (p.clip) {
        k.cmp = kGsAlways;
        k.dwrite = zte && !zmsk && mrp_zfit_ ? 1u : 0u;
        if (k.dwrite != 0u) sky_depth = std::clamp(static_cast<float>((0.0 - mrp_za_) * kMrpDepth / mrp_zb_), 0.0f, 1.0f), mrp_sky_d_ = std::max(sky_depth, 1e-7f);
    }
    // (testing, RAC2_MRP_PROGS=1: every 600 vsyncs, per VU1 program and records, the 3D's primitives, their depth test and write,
    // and how far their Q is from what their GS Z says through the tfrags' fit -- a program with another projection stands out)
    static const bool progs_stats = std::getenv(RAC_ENV("MRP_PROGS")) != nullptr;
    if (progs_stats && mrp_draw && !mrp_3d && p.type == 6 && p.v.size() >= 2) {  // (keys 3: the EE's 3D sprites, 4: the 2D's)
        ProgStat& ps = prog_stats_[mrp_eez ? 3 : 4];
        const float dx = std::fabs(p.v[1].x - p.v[0].x) * rt_sx(*rt), dy = std::fabs(p.v[1].y - p.v[0].y) * rt_sy(*rt);
        if (dx > 0.0f && dy > 0.0f) ++ps.sprites, ps.log_aspect += std::log(static_cast<double>(dx / dy));
    }
    if (progs_stats && mrp_3d && mrp_zfit_ && !p.v.empty()) {
#if RAC_GS_GPU_MRP
        const std::uint64_t key = tie ? (tie_of(p)->t->moby ? 2 : 1) : p.clip ? 5 : vu1::program_hash(p.vu_start >> 12);
#else
        const std::uint64_t key = p.clip ? 5 : vu1::program_hash(p.vu_start >> 12);
#endif
        ProgStat& ps = prog_stats_[key];
        if (p.type == 6 && p.v.size() >= 2) {
            const float dx = std::fabs(p.v[1].x - p.v[0].x) * rt_sx(*rt), dy = std::fabs(p.v[1].y - p.v[0].y) * rt_sy(*rt);
            if (dx > 0.0f && dy > 0.0f) ++ps.sprites, ps.log_aspect += std::log(static_cast<double>(dx / dy));
        }
        ++ps.prims;
        ps.zte += zte;
        ps.zwrite += k.dwrite;
        for (const gs::Vertex& v : p.v) {
            if (!(v.q > 0.0f) || !std::isfinite(v.q)) continue;
            const double qz = (static_cast<double>(v.z) - mrp_za_) / mrp_zb_;  // (the Q the world's projection gives that Z)
            ps.ratio += qz > 0 ? static_cast<double>(v.q) / qz : 0.0;
            ++ps.verts;
        }
    }
    // (the fit's samples: the tfrags' vertices -- the terrain, the world's projection; Q = 1 / w)
    if (mrp_3d && !tie && p.type == 3 && bits(s.prim, 8, 1) == 0 && zte && vu1::program_hash(p.vu_start >> 12) == kTfragProgram)
        for (const gs::Vertex& v : p.v)
            if (v.q > 0.0f && std::isfinite(v.q)) {
                const double q = v.q, z = static_cast<double>(v.z);
                mrp_fit_[0] += 1;
                mrp_fit_[1] += q;
                mrp_fit_[2] += z;
                mrp_fit_[3] += q * q;
                mrp_fit_[4] += q * z;
            }

    // blending
    std::uint32_t mask = 15u;
    if (fpsm == CT24 || fpsm == Z24) mask &= ~8u;
    for (int i = 0; i < 4; ++i)
        if (((fbmsk >> (8 * i)) & 0xffu) == 0xffu) mask &= ~(1u << i);
    if (ex_ != nullptr && !mrp_) {
        // (extras, for now: GS behaviour, docs/gs.md 6.1) FBMSK bits inside a channel the draw writes: the shader keeps them from
        // the target's pixel (local read; GsPush flags bit 28, the mask in its last word), an unblended draw only (the mask
        // applies after the blend). A 16-bit frame's channel is the byte's top five bits, its alpha bit 31. (Deadlocked's level 2
        // gets a texture's bytes into its frame's pixels' halves by a CT16 sprite with 0x00003fff.)
        for (int i = 0; i < 4; ++i) {
            const std::uint32_t m = is16(fpsm) ? (i < 3 ? 0xf8u : 0x80u) : 0xffu;
            if (((fbmsk >> (8 * i)) & m) == m) mask &= ~(1u << i);
        }
        const std::uint32_t live = is16(fpsm) ? 0x80f8f8f8u : (fpsm == CT24 || fpsm == Z24) ? 0x00ffffffu : 0xffffffffu;
        std::uint32_t whole = 0;
        for (int i = 0; i < 4; ++i)
            if ((mask & (1u << i)) == 0) whole |= 0xffu << (8 * i);
        const bool tme_on = (pu.flags & 1u) != 0;
        if ((fbmsk & live & ~whole) != 0 && bits(s.prim, 6, 1) == 0 && caps_.fetch && (fetch || !tme_on || caps_.dst_read)) {
            if (!fetch && !tme_on) {
                fetch = true;
                k.tex = rt->color;
                k.pad |= 1u;
                ++st_fetches_;
            } else if (!fetch) {
                dstread = true;
            }
            pu.flags |= 1u << 28;
            pu.xyoff = fbmsk;
        }
    }
    std::uint32_t pkey = 0;
    k.bconst = 0.0f;
    if (bits(s.prim, 6, 1) != 0) {
        const std::uint32_t a = bits(s.alpha, 0, 2), b = bits(s.alpha, 2, 2), c = bits(s.alpha, 4, 2), d = bits(s.alpha, 6, 2);
        const std::uint32_t fix = bits(s.alpha, 32, 8);
        const int ds = static_cast<int>(a == 0) - static_cast<int>(b == 0);
        const int dd = static_cast<int>(a == 1) - static_cast<int>(b == 1);
        const bool sd = d == 0, cd = d == 1;
        const bool neg_s = ds < 0 && !sd;
        std::uint32_t f = kGsSrc1Alpha, omf = kGsOneMinusSrc1Alpha;
        if (c == 1 && (fpsm == CT24 || fpsm == Z24)) {  // a 24-bit frame has no alpha: Ad is 0x80 (1.0)
            f = kGsOne;
            omf = kGsZero;
        } else if (c == 1 && fpsm == CT32 && (fetch || caps_.dst_read)) {  // Ad read by the shader (SRC1 its factor)
            dstread = dstread || !fetch;
        } else if (c == 1) {
            f = kGsDstAlpha;
            omf = kGsOneMinusDstAlpha;
            if (!warned_ad_) {
                warned_ad_ = true;
                std::fprintf(stderr, "[%s] blending with C = Ad: approximated\n", tag_);
            }
        } else if (c == 2) {
            f = kGsConstantAlpha;
            omf = kGsOneMinusConstantAlpha;
            k.bconst = std::min(1.0f, static_cast<float>(fix) / 128.0f);
        }
        std::uint32_t dst = kGsZero;
        bool neg_d = false;
        if (dd == 0) dst = cd ? kGsOne : kGsZero;
        else if (dd > 0) dst = cd ? kGsOne : f;  // (1 + C: as 1)
        else if (cd) dst = omf;
        else {
            dst = f;
            neg_d = true;
        }
        std::uint32_t op = kGsAdd;
        std::uint32_t srcf = kGsOne;
        if (!neg_s && neg_d) op = kGsSubtract;
        else if (neg_s && !neg_d) op = kGsReverseSubtract;
        else if (neg_s && neg_d) srcf = dst = kGsZero;
        const bool ad_read = c == 1 && f == kGsSrc1Alpha;
        pu.blend = 1u | ((c == 0 ? 0u : c == 2 ? 1u : ad_read ? 3u : 2u) << 1) | ((a == 0) ? 8u : 0u) | ((b == 0) ? 16u : 0u) | (sd ? 32u : 0u) |
                   (neg_s ? 64u : 0u) | (fix << 8);
        if (bits(s.pabe, 0, 1) != 0 && op == kGsAdd && dst == kGsSrc1Alpha) pu.blend |= 128u;
        pkey = 1u | (static_cast<std::uint32_t>(op) << 1) | (static_cast<std::uint32_t>(srcf) << 3) | (static_cast<std::uint32_t>(dst) << 8);
    }
    if (tie) {
        pkey |= kGsPipeTie;
        pu.xyoff = bits(s.xyoffset, 0, 16) | bits(s.xyoffset, 32, 16) << 16;
    }
    // (the MRP's textures: the mip from the screen, RAC2_MRP_MIP=faithful the GS's)
    if ((mrp_3d || mrp_eez) && mrp_full()) {
        static const bool no_screen = std::getenv(RAC_ENV("MRP_NO_SCREEN_MIP")) != nullptr, no_smooth = std::getenv(RAC_ENV("MRP_NO_SMOOTH")) != nullptr;  // (testing)
        if (!no_screen && full_tex_drawn) pu.flags |= 1u << 26;  // (the GS's own levels keep its LOD: its atlases' levels are not always a chain)
        // (not a primitive whose texture is its own target: the game counts there in the GS's integers. Its shadows' volumes multiply the
        // frame's alpha, 127, by 130 / 128 for a front face and by 127 / 128 for a back one, each rounded down: 128, then 127 again
        // where both cover the pixel. Unrounded, the target's rounding to the nearest made it 129, then 128: the whole volume dark)
        const bool counts = fetch && (pu.flags & 1u) != 0;
        if (!no_smooth && !counts) pu.flags |= 1u << 27;
        static const bool own_bilinear = [] {  // (testing, RAC2_MRP_GPU_BILINEAR=0: the bilinear filter always gs_main.glsl's own, four fetches)
            const char* e = std::getenv(RAC_ENV("MRP_GPU_BILINEAR"));
            return e != nullptr && std::atoi(e) == 0;
        }();
        if (own_bilinear) pu.flags |= 1u << 30;
    }
    // (a moby's primitives from its VU1 program, not a record -- the clipping program's --: their Q's numerator is their own
    // moby's, not the last record's, so their depth from their GS Z through the frame's fit, as the EE's 3D: the GS's Z is
    // the world's and the mobys' alike. With the last record's numerator, crates showed through the walls in front of them)
    static const bool moby_q = std::getenv(RAC_ENV("MRP_MOBY_Q")) != nullptr;  // (testing: the last record's numerator, as before)
    // (and any VU1 primitive whose Q is not the world's 1 / w -- its Q over the Q its GS Z gives through the fit outside 0.8 ..
    // 1.25: another projection, the sky's shells and their mountains (Q 270 to 840 times the world's: drawn in front of
    // everything) --: the GS's Z is what the PS2 compared them by)
    bool q_foreign = false;
    if (mrp_3d && !tie && !p.clip && mrp_zfit_ && zte && !p.v.empty()) {
        double r = 0;
        int n = 0;
        for (const gs::Vertex& v : p.v) {
            const double qz = (static_cast<double>(v.z) - mrp_za_) / mrp_zb_;
            if (!(v.q > 0.0f) || !std::isfinite(v.q) || !(qz > 0)) continue;
            r += static_cast<double>(v.q) / qz;
            ++n;
        }
        q_foreign = n == 0 || r < 0.8 * n || r > 1.25 * n;
    }
    // (testing, RAC2_MRP_DEPTH=z: every VU1 primitive's depth from its GS Z, =q: from its Q, the mobys' and the foreign ones' too)
    static const char* const depth_env = std::getenv(RAC_ENV("MRP_DEPTH"));
    static const int depth_mode = depth_env == nullptr ? 0 : depth_env[0] == 'z' ? 1 : depth_env[0] == 'q' ? 2 : 0;
    const bool moby_z = mrp_3d && !tie && !p.clip && mrp_zfit_ && zte && !moby_q && depth_mode != 2 && (depth_mode == 1 || mrp_moby || q_foreign);
    if (mrp_3d && !moby_z) {
        pkey |= kGsPipeMrp;
        pu.target[3] = kMrpDepth;  // (the records' depth from their own w: tie_main.glsl; a VU1 primitive's from its Q, 1 / w)
#if RAC_GS_GPU_MRP
        if (tie && tie_of(p)->t != nullptr && !tie_of(p)->t->moby && mrp::world_native_on()) {
            pu.flags |= 1u << 28;  // (a tie's or shrub's in clip space)
            // (RAC2_MRP_TIE_VS_FAST, 1 by default; 0: as before) tie_main.glsl's world vertex without the GS's position (bit 29: the sky's
            // in gs_vert.glsl, never a tie's)
            static const bool vs_fast = [] {
                const char* e = std::getenv(RAC_ENV("MRP_TIE_VS_FAST"));
                return e == nullptr || std::atoi(e) != 0;
            }();
            if (vs_fast && !tie_verify_) pu.flags |= 1u << 29;
        }
#endif
        // (a moby record's -- the native mobys' too --: its depth from its GS Z through the fit, as the VU1 mobys' (moby_z), not from
        // its w: its w is not the world's (num / w is its Q), and the tfrags' depth is their Q's -- the glass floors over the
        // mobys, the sky's mountains through them. RAC2_MRP_MOBY_DEPTH=w: from its w, as before)
        [[maybe_unused]] static const bool moby_w = std::getenv(RAC_ENV("MRP_MOBY_DEPTH")) != nullptr && std::getenv(RAC_ENV("MRP_MOBY_DEPTH"))[0] == 'w';
#if RAC_GS_GPU_MRP
        if (tie && tie_of(p)->t != nullptr && tie_of(p)->t->moby && mrp_zfit_ && !moby_w) {
            pu.flags |= 1u << 31;
            pu.target[2] = static_cast<float>(mrp_za_);
            pu.target[3] = static_cast<float>(kMrpDepth / mrp_zb_);
        }
#endif
        if (p.clip) {  // (the MRP's sky: gs_vert.glsl, in clip space; its depth in target.z)
            pu.flags |= 1u << 29;
            pu.target[2] = sky_depth;
        }
    } else if (mrp_eez || moby_z) {  // (q = (Z - a) / b: the depth (Z - a) * k / b)
        pkey |= kGsPipeMrpZ;
        pu.target[2] = static_cast<float>(mrp_za_);
        pu.target[3] = static_cast<float>(kMrpDepth / mrp_zb_);
    }
    // (its pixels marked for the occlusion: a moby's solid draw only -- one that writes and tests the depth; not its effects, glows or
    // shadows, nor a draw over everything)
    if (caps_.ao_marks && mrp_3d && mrp_moby && k.dwrite != 0u && k.cmp != kGsAlways) pkey |= kGsPipeMoby;
    if (fetch) pkey |= kGsPipeFetch;
    else if (dstread) {
        pkey |= kGsPipeDst;
        k.pad |= 3u;
    }
    // the scissor, in the target's pixels
    const float fx = rt_sx(*rt), fy = rt_sy(*rt);
    const auto ix0 = static_cast<std::int32_t>(std::floor(static_cast<float>(std::max(-full, sx0) + fmx) * fx));
    const auto iy0 = static_cast<std::int32_t>(std::floor(static_cast<float>(std::max(0, sy0)) * fy));
    k.sc.x = ix0;
    k.sc.y = iy0;
    const std::int32_t sw = std::min(static_cast<std::int32_t>(rt->color->w), static_cast<std::int32_t>(std::floor(static_cast<float>(std::min(sx1, fw - 1 + full) + 1 + fmx) * fx))) - ix0;
    const std::int32_t sh = std::min(static_cast<std::int32_t>(rt->color->h), static_cast<std::int32_t>(std::floor(static_cast<float>(std::min(sy1, static_cast<int>(kRtRows) - 1) + 1) * fy))) - iy0;
    if (sw <= 0 || sh <= 0) return;
    k.sc.w = static_cast<std::uint32_t>(sw);
    k.sc.h = static_cast<std::uint32_t>(sh);

    // the fragments' alpha bounded (the vertices', the texture's): a test all of them pass, or all fail, is one half only
    int one_half = 0;  // 1 the passing one, 2 the failing one
    static const bool no_one_half = std::getenv(RAC_ENV("NO_ONE_HALF")) != nullptr;  // (testing)
    // (ATST NEVER: every fragment fails, whatever its alpha -- the failing half only, even with a texture whose alpha is not known: the
    // game's full-screen copy of its 3D onto itself, a frame read as a texture, drew a whole screen of fragments all discarded first.
    // RAC2_MRP_NEVER_HALF=0: both halves, as before)
    static const bool never_half = [] {
        const char* e = std::getenv(RAC_ENV("MRP_NEVER_HALF"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    if (ate_on && !no_one_half && never_half && atst == 0) one_half = 2;
    else if (ate_on && !no_one_half && (!tme_reg || arange_img != nullptr)) {
        std::uint32_t vlo = 255, vhi = 0;
        for (std::size_t i = 0; i < p.v.size(); ++i) {
            vlo = std::min<std::uint32_t>(vlo, p.v[i].a);
            vhi = std::max<std::uint32_t>(vhi, p.v[i].a);
        }
#if RAC_GS_GPU_MRP
        if (tie) {  // (the instance's colours; a batch's, all its instances')
            for (std::uint32_t bi = 0; bi < p.n; ++bi) {
                const mrp::TieDraw* e = p.n > 1 ? tie_of(p)->batch[p.b0 + bi] : tie_of(p);
                if (draw_fast() && bi + 8 < p.n) _mm_prefetch(reinterpret_cast<const char*>(tie_of(p)->batch[p.b0 + bi + 8]) + offsetof(mrp::TieDraw, col_alpha), _MM_HINT_T0);
                if (e->col_alpha == UINT32_MAX) e->col_alpha = col_alpha_range(e->col.data(), e->col.size());
                vlo = std::min(vlo, e->col_alpha & 0xffu);
                vhi = std::max(vhi, e->col_alpha >> 8);
            }
        }
        if (tfrag) vlo = tfrag_of(p)->l.alpha_lo, vhi = tfrag_of(p)->l.alpha_hi;  // (the GPU's colours: their bounds, tfrag_layout)
#endif
        std::uint32_t lo = vlo, hi = vhi;
        const std::uint32_t tfx = bits(s.tex0, 35, 2);
        if (tme_reg && bits(s.tex0, 34, 1) != 0) {
            std::uint32_t r = alpha_range(*arange_img);
            if (arange_mip)
                for (int i = 0; i < p.mip_n && i < 3; ++i)
                    if (p.mip_tex[i]) {
                        const std::uint32_t m = alpha_range(*p.mip_tex[i]);
                        r = std::min(r & 255u, m & 255u) | std::max(r >> 8, m >> 8) << 8;
                    }
            const std::uint32_t tlo = r & 255u, thi = r >> 8;
            if (tfx == 0) lo = std::min(255u, vlo * tlo / 128), hi = std::min(255u, vhi * thi / 128);
            else if (tfx == 2) lo = std::min(255u, tlo + vlo), hi = std::min(255u, thi + vhi);
            else lo = tlo, hi = thi;
        }
        auto pass = [&](std::uint32_t a) {
            switch (atst) {
            case 0: return false;
            case 2: return a < aref;
            case 3: return a <= aref;
            case 4: return a == aref;
            case 5: return a >= aref;
            case 6: return a > aref;
            case 7: return a != aref;
            default: return true;
            }
        };
        const bool in = aref >= lo && aref <= hi;
        bool all_pass, all_fail;
        if (atst == 4) all_pass = lo == hi && lo == aref, all_fail = !in;
        else if (atst == 7) all_pass = !in, all_fail = lo == hi && lo == aref;
        else all_pass = pass(lo) && pass(hi), all_fail = !pass(lo) && !pass(hi);
        one_half = all_pass ? 1 : all_fail ? 2 : 0;
    }

    GsDrawKey k2;
    std::uint32_t mask1 = mask;
    if (two) {
        k2 = k;
        k2.push.flags |= 1u << 18;
        std::uint32_t mask2 = mask;
        if (afail == 1) k2.dwrite = 0;
        else if (afail == 2) mask2 = 0;
        else {
            mask2 &= 7u;
            k2.dwrite = 0;
        }
        if (one_half != 0) {
            if (one_half == 2) {
                k = k2;
                mask1 = mask2;
            }
            k.push.flags &= ~(64u | (1u << 18));
            two = false;
            ++st_two_one_;
        } else {
            k2.pipe = pkey | (mask2 << 13);
        }
    } else if (one_half == 1) {
        k.push.flags &= ~64u;
    }
    static const bool early_z_on = [] {
        const char* e = std::getenv(RAC_ENV("MRP_EARLY_Z"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    const std::uint32_t ez = early_z_on && caps_.early_z && (k.push.flags & 64u) == 0 && !fetch && !dstread ? kGsPipeEarlyZ : 0u;
    // (the MRP's precision, 27, and no frame read as a texture nor a T8 inside one -- 20, 21, 24 --, at scale 1: gs_simple.frag, the same
    // pixels from a shader without those kinds. RAC2_MRP_SIMPLE_FRAG=0: gs.frag always, testing)
    static const bool simple_on = [] {
        const char* e = std::getenv(RAC_ENV("MRP_SIMPLE_FRAG"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    constexpr std::int32_t kOne = 0x3f800000;  // (1.0f's bits: toff's scale)
    const bool simple = simple_on && caps_.simple && !fetch && !dstread && (k.push.flags & (1u << 27)) != 0 &&
                        (k.push.flags & ((1u << 20) | (1u << 21) | (1u << 24))) == 0 &&
                        ((k.push.flags & 1u) == 0 || (k.push.toff[2] == kOne && k.push.toff[3] == kOne));
    k.pipe = pkey | ez | (simple ? kGsPipeSimple : 0u) | (mask1 << 13);
    if (two && simple) k2.pipe |= kGsPipeSimple;  // (AFAIL's other half: the same texture)

#if RAC_GS_GPU_MRP
    if (simple && mrp_3d && mrp_moby) {
        const auto slot = static_cast<std::uint32_t>(hooks().moby_material(p, tie ? tie_of(p) : nullptr));
        k.push.mip |= slot << 16;
        if (two) k2.push.mip |= slot << 16;
    }
#endif

    // (what casts the sun's shadows: the solid 3D -- its first half only, where the alpha test has two)
    if (mrp_3d && !p.clip && k.dwrite != 0u && k.cmp != kGsAlways && k.cmp != kGsNever && !fetch && !dstread && (k.pad >> 2) == 0 && shadows_level() != 0)
        k.pipe |= kGsPipeCast;

    static const bool no_cover = std::getenv(RAC_ENV("NO_COVER")) != nullptr;  // (testing)
    // (a tie's strips whose pixels must be checked against the batch's -- cover: their triangles made here for the coverage, drawn
    // by tie.vert; not AFAIL's two halves in the MRP's 3D, which has a depth buffer of its own: the batch's halves drawn one after
    // the other, as rac1-native's)
    const bool two_cover = two && !mrp_3d;
    [[maybe_unused]] const bool tie_cov = tie && (two_cover || (k.pad & 1u) != 0) && !two_exact_ && !no_cover;
    // (DATE on the destination alpha's top bit 1 over pixels whose alpha a full-screen sprite set below 128 -- the game's shadow pass:
    // its 3D's alpha 127 everywhere, the shadows' volumes adding to it, then the darkening of the pixels at 128 or above --: drawn only
    // over the box of the alpha written since, nothing where none was -- 0.5 ms a vsync at 5120 x 1440, all but the shadows' pixels
    // failing the test. RAC2_MRP_DATE_BOX=0: the whole primitive, as before)
    static const bool date_box = [] {
        const char* e = std::getenv(RAC_ENV("MRP_DATE_BOX"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    if (date_box && fpsm == CT32) {
        auto inside = [](const std::array<int, 4>& r, int x0, int y0, int x1, int y1) { return x0 >= r[0] && y0 >= r[1] && x1 <= r[2] && y1 <= r[3]; };
        const bool date1 = (pu.flags & (1u << 22)) != 0 && (pu.flags & (1u << 23)) != 0;
        // (the pixels a sprite covers: their centres inside it, the scissor's)
        const int ix0 = std::max(sx0, static_cast<int>(std::ceil(minx))), ix1 = std::min(sx1 + 1, static_cast<int>(std::ceil(maxx)));
        const int iy0 = std::max(sy0, static_cast<int>(std::ceil(miny))), iy1 = std::min(sy1 + 1, static_cast<int>(std::ceil(maxy)));
        if (date1 && p.type == 6 && ix1 > ix0 && iy1 > iy0 && rt->a_low[2] > rt->a_low[0] && inside(rt->a_low, ix0, iy0, ix1, iy1)) {
            int hx0 = INT32_MAX, hy0 = INT32_MAX, hx1 = INT32_MIN, hy1 = INT32_MIN;
            for (const auto& h : rt->a_high) {
                const int x0 = std::max(ix0, h[0]), y0 = std::max(iy0, h[1]), x1 = std::min(ix1, h[2]), y1 = std::min(iy1, h[3]);
                if (x1 <= x0 || y1 <= y0) continue;
                hx0 = std::min(hx0, x0), hy0 = std::min(hy0, y0), hx1 = std::max(hx1, x1), hy1 = std::max(hy1, y1);
            }
            if (hx1 <= hx0 || hy1 <= hy0) return;  // (no pixel can pass)
            const auto sx = static_cast<std::int32_t>(std::floor(static_cast<float>(hx0) * fx)), sy = static_cast<std::int32_t>(std::floor(static_cast<float>(hy0) * fy));
            // (to the sprite's far edge: its pixels are those from (x + 0.5) times the scale -- gs_vert.glsl's -- to (x1 + 0.5) times it. Cut at
            // x1 times it, each strip left its last half GS pixel undarkened: a light line down the shadows every 32 pixels)
            const auto ex = static_cast<std::int32_t>(std::ceil((static_cast<float>(hx1) + 0.5f) * fx)), ey = static_cast<std::int32_t>(std::ceil((static_cast<float>(hy1) + 0.5f) * fy));
            const std::int32_t nx0 = std::max(k.sc.x, sx), ny0 = std::max(k.sc.y, sy);
            const std::int32_t nx1 = std::min(k.sc.x + static_cast<std::int32_t>(k.sc.w), ex), ny1 = std::min(k.sc.y + static_cast<std::int32_t>(k.sc.h), ey);
            if (nx1 <= nx0 || ny1 <= ny0) return;
            k.sc = {nx0, ny0, static_cast<std::uint32_t>(nx1 - nx0), static_cast<std::uint32_t>(ny1 - ny0)};
            if (two) k2.sc = k.sc;
        }
        if ((mask & 8u) != 0) {
            // (an alpha below 128 wherever it writes: the vertices' -- untextured or TCC 0 --, or modulated by a texel from vertices'
            // 64 or less, no FBA; and at every pixel of a sprite: no DATE, the depth test always passing, the alpha test's failing half
            // writing the alpha too)
            const bool tcc = tme_reg && bits(s.tex0, 34, 1) != 0;
            bool low_val = bits(s.fba, 0, 1) == 0 && (!tcc || bits(s.tex0, 35, 2) == 0);
            for (const gs::Vertex& v : p.v) low_val = low_val && v.a < (tcc ? 65 : 128);
            const bool low = low_val && p.type == 6 && bits(s.test, 14, 1) == 0 && (!zte || ztst == 1) && (!ate_on || afail == 1 || one_half == 1) &&
                             ix1 > ix0 && iy1 > iy0;
            auto& l = rt->a_low;
            auto& hs = rt->a_high;
            if (low) {
                const std::array<int, 4> r{ix0, iy0, ix1, iy1};
                if (l[2] <= l[0] || inside(r, l[0], l[1], l[2], l[3])) l = r;
                else if (r[1] == l[1] && r[3] == l[3] && r[0] <= l[2] && r[2] >= l[0]) l = {std::min(l[0], r[0]), l[1], std::max(l[2], r[2]), l[3]};
                else if (r[0] == l[0] && r[2] == l[2] && r[1] <= l[3] && r[3] >= l[1]) l = {l[0], std::min(l[1], r[1]), l[2], std::max(l[3], r[3])};
                else if (!inside(l, r[0], r[1], r[2], r[3]) && (r[2] - r[0]) * (r[3] - r[1]) > (l[2] - l[0]) * (l[3] - l[1])) l = r;
                // (its pixels low now: the rectangles that may not be, less it)
                std::vector<std::array<int, 4>> left;
                for (const auto& h : hs) {
                    if (h[0] >= r[2] || h[2] <= r[0] || h[1] >= r[3] || h[3] <= r[1]) {
                        left.push_back(h);
                        continue;
                    }
                    if (h[1] < r[1]) left.push_back({h[0], h[1], h[2], r[1]});
                    if (h[3] > r[3]) left.push_back({h[0], r[3], h[2], h[3]});
                    const int y0 = std::max(h[1], r[1]), y1 = std::min(h[3], r[3]);
                    if (h[0] < r[0]) left.push_back({h[0], y0, r[0], y1});
                    if (h[2] > r[2]) left.push_back({r[2], y0, h[2], y1});
                }
                hs.swap(left);
            } else if (!low_val) {
                const std::array<int, 4> r = p.type == 6 && ix1 > ix0 && iy1 > iy0 ? std::array<int, 4>{ix0, iy0, ix1, iy1} : std::array<int, 4>{bx0, by0, bx1 + 1, by1 + 1};
                // (inside one already: nothing new; too many: it joins the one whose box it adds the fewest pixels to -- the pairs'
                // search a primitive, the world's thousands, was 8 % of the drawing thread)
                bool in = false;
                if (draw_fast())
                    for (const auto& h : hs) in = in || inside(h, r[0], r[1], r[2], r[3]);
                if (!in) hs.push_back(r);
                if (draw_fast() && hs.size() > 32) {
                    auto area = [](const std::array<int, 4>& a) { return static_cast<long>(a[2] - a[0]) * (a[3] - a[1]); };
                    long best = LONG_MAX;
                    std::size_t bi = 0;
                    for (std::size_t i = 0; i + 1 < hs.size(); ++i) {
                        const auto& h = hs[i];
                        const long c = area({std::min(h[0], r[0]), std::min(h[1], r[1]), std::max(h[2], r[2]), std::max(h[3], r[3])}) - area(h);
                        if (c < best) best = c, bi = i;
                    }
                    auto& h = hs[bi];
                    h = {std::min(h[0], r[0]), std::min(h[1], r[1]), std::max(h[2], r[2]), std::max(h[3], r[3])};
                    hs.pop_back();
                }
            }
            while (hs.size() > 32) {  // (too many: the two whose box adds the fewest pixels, one)
                auto area = [](const std::array<int, 4>& r) { return static_cast<long>(r[2] - r[0]) * (r[3] - r[1]); };
                long best = LONG_MAX;
                std::size_t bi = 0, bj = 1;
                for (std::size_t i = 0; i < hs.size(); ++i)
                    for (std::size_t j = i + 1; j < hs.size(); ++j) {
                        const std::array<int, 4> u{std::min(hs[i][0], hs[j][0]), std::min(hs[i][1], hs[j][1]), std::max(hs[i][2], hs[j][2]), std::max(hs[i][3], hs[j][3])};
                        const long c = area(u) - area(hs[i]) - area(hs[j]);
                        if (c < best) best = c, bi = i, bj = j;
                    }
                hs[bi] = {std::min(hs[bi][0], hs[bj][0]), std::min(hs[bi][1], hs[bj][1]), std::max(hs[bi][2], hs[bj][2]), std::max(hs[bi][3], hs[bj][3])};
                hs.erase(hs.begin() + static_cast<std::ptrdiff_t>(bj));
            }
        }
    }
    GsImage* depth = mrp_draw ? mrp_targets_[rt->fbp].depth : depth_for(zbp, rt->color->w, rt->color->h);
    if (depth == nullptr) return;
    if (rt->pend_hi > rt->pend_lo && cur_rt_ == rt) {  // (an upload since: drawn before this primitive)
        flush_batch();
        end_rendering();
    }
    set_target(rt, depth);
    if (!rendering_ && rt->pend_hi > rt->pend_lo) apply_pending(gs, *rt);
    if (!rt->gpu_dirty) rt->gd_lo = rt->gd_hi = static_cast<std::uint32_t>(by0);
    rt->gpu_dirty = true;
    rt->gd_lo = std::min(rt->gd_lo, static_cast<std::uint32_t>(by0));
    rt->gd_hi = std::max(rt->gd_hi, static_cast<std::uint32_t>(by1) + 1);
    rt->add_dirty(bx0, by0, bx1 + 1, by1 + 1);
    rt->pages_drawn(bx0, by0, bx1 + 1, by1 + 1);

    // the vertices
    const bool flat = bits(s.prim, 3, 1) == 0;
    const bool fst = bits(s.prim, 8, 1) != 0;
    auto put = [&](GsVertex& o, const gs::Vertex& v, const gs::Vertex& col) {
        o.x = v.x + static_cast<float>(fmx);
        o.y = v.y;
        o.z = v.z;
        o.rgba = static_cast<std::uint32_t>(col.r) | (static_cast<std::uint32_t>(col.g) << 8) | (static_cast<std::uint32_t>(col.b) << 16) |
                 (static_cast<std::uint32_t>(col.a) << 24);
        if (fst) {
            o.s = v.u;
            o.t = v.v;
            o.q = 1.0f;
        } else {
            o.s = v.s;
            o.t = v.t;
            o.q = v.q;
        }
        o.fog = (k.push.filter & kCellVertex) != 0 ? std::bit_cast<float>(cell_code) : static_cast<float>(v.fog);
    };
#if RAC_GS_GPU_MRP
    if (tfrag) {  // (mrp_tfrag.comp: the record's triangles, the group's in order; GsVertex as gs.vert / mrp_gs.vert read them)
        const mrp::TfragDraw& d = *tfrag_of(p);
        const mrp::TfragGroup& g = d.l.groups[p.group];
        const bool reads = (k.pad & 1u) != 0;
        bool fresh = false;
        const std::uint32_t vb = ((two_cover || reads) && !two_exact_ && !no_cover) ? UINT32_MAX : tfrag_->add(slot_i_, d, s.xyoffset, flat, fresh);
        if (vb == UINT32_MAX) {
            ++tfrag_->st_cpu_why_[two_cover ? 1 : reads ? 2 : 3];
            draw_tfrag_cpu(gs, p);
            return;
        }
        // (the fit's samples, as the replica's tfrag vertices gave them: Z = a + b q)
        if (fresh && mrp_3d && zte && !fst) tfrag_->fit(d, mrp_fit_);
        const std::uint32_t first = vb + 3 * g.first_tri;
        if (tfrag_->verify()) tfrag_->expect(slot_i_, d, p.group, first, s.xyoffset, flat);
        flush_batch();
        record(k, tfrag_->out(slot_i_), first, 3 * g.ntri);
        if (two) record(k2, tfrag_->out(slot_i_), first, 3 * g.ntri);
        return;
    }
    if (tie && p.n > 1 && tie_cov) {  // (a batch whose triangles are checked for their coverage: one by one)
        gs::Primitive one = p;
        
        for (std::uint32_t bi = 0; bi < p.n; ++bi) {
            tie_one(one, p, tie_of(p)->batch[p.b0 + bi]);
            draw_inner(gs, one);
        }
        return;
    }
    if (tie && p.n > 1) {  // (a batch: the group's vertices for each instance in turn, tie.vert's as one's)
        const TiePlanRef& pr = tie_plan_ref(*tie_of(p)->t);
        const TieGroupRef& gr = pr.groups[p.group];
        const std::uint32_t nv = 3 * gr.n, unit = tie_unit(), base = tie_base(*tie_of(p)->t);
        const std::uint32_t* vr = pr.vref[flat ? 1 : 0].data() + gr.first;
        const bool indexed = unit == 8 && tie_indexed();
        const int f = flat ? 1 : 0;
        ++st_tie_batches_;
        st_tie_batched_ += p.n;
        // (RAC2_MRP_TIE_INST) one instanced draw (two for both halves): per instance its record's word, the group's refs and indices the
        // template's own -- the same triangles in the same order, instance after instance
        GsBuffer* ibuf = nullptr;
        std::uint32_t ifirst = 0;
        std::uint32_t* iw = indexed && (k.pipe & kGsPipeMrp) != 0 && tie_inst() && tie_inst_place(pr) ? inst_words(p.n, ibuf, ifirst) : nullptr;
        if (iw != nullptr) {
            std::uint32_t n = 0;
            for (; n < p.n; ++n) {
                if (draw_fast() && n + 4 < p.n) {
                    const char* r = reinterpret_cast<const char*>(tie_of(p)->batch[p.b0 + n + 4]);
                    _mm_prefetch(r, _MM_HINT_T0);
                    _mm_prefetch(r + 64, _MM_HINT_T0);
                }
                if (draw_fast() && n + 2 < p.n) {
                    const mrp::TieDraw* e2 = tie_of(p)->batch[p.b0 + n + 2];
                    const char* c = reinterpret_cast<const char*>(e2->col.data());
                    const std::size_t nb = std::min<std::size_t>(e2->col.size() * 4, 512);
                    for (std::size_t o = 0; o < nb; o += 64) _mm_prefetch(c + o, _MM_HINT_T0);
                }
                const std::uint32_t ib = tie_record(*tie_of(p)->batch[p.b0 + n], base);
                if (ib == UINT32_MAX) break;
                iw[n] = ib;
            }
            if (n != 0 && add_instanced(k, two ? &k2 : nullptr, ibuf, pr.inst_idx[f] + gr.first, nv, static_cast<std::int32_t>(pr.inst_ref[f] + gr.ufirst[f]),
                                        ifirst, n))
                st_tie_gpu_ += n;
            else
                n = 0;
            if (n < p.n) {  // (no room for a record: the rest one by one, as before)
                gs::Primitive one = p;
                for (std::uint32_t bi = n; bi < p.n; ++bi) {
                    tie_one(one, p, tie_of(p)->batch[p.b0 + bi]);
                    draw_inner(gs, one);
                }
            }
            return;
        }
        for (std::uint32_t bi = 0; bi < p.n; ++bi) {
            const mrp::TieDraw* e = tie_of(p)->batch[p.b0 + bi];
            // (the instances ahead on their way -- their records and colours written by another thread, not in this core's caches: the
            // copy of the colours waited for them, 20 % of the drawing thread on level 1): the record 4 ahead, the colours 2 ahead
            if (draw_fast() && bi + 4 < p.n) {
                const char* r = reinterpret_cast<const char*>(tie_of(p)->batch[p.b0 + bi + 4]);
                _mm_prefetch(r, _MM_HINT_T0);
                _mm_prefetch(r + 64, _MM_HINT_T0);
            }
            if (draw_fast() && bi + 2 < p.n) {
                const mrp::TieDraw* f = tie_of(p)->batch[p.b0 + bi + 2];
                const char* c = reinterpret_cast<const char*>(f->col.data());
                const std::size_t nb = std::min<std::size_t>(f->col.size() * 4, 512);
                for (std::size_t o = 0; o < nb; o += 64) _mm_prefetch(c + o, _MM_HINT_T0);
            }
            const std::uint32_t ib = tie_record(*e, base);
            if (indexed && ib != UINT32_MAX) {  // (the group's distinct references once, the triangles' corners as indices)
                std::uint32_t* ix = nullptr;
                std::uint32_t vb0 = 0;
                auto* iob = static_cast<std::uint8_t*>(add_units_indexed(k, two ? &k2 : nullptr, gr.un[f], nv, ix, vb0));
                if (tie_put_indexed(iob, ix, vb0, ib, pr.uref[f].data() + gr.ufirst[f], gr.un[f], pr.uidx[f].data() + gr.first, nv)) continue;
            }
            auto* ob = ib == UINT32_MAX ? nullptr : static_cast<std::uint8_t*>(add_units(k, two ? &k2 : nullptr, nv, unit));
            if (ob == nullptr) {  // (no room: the rest one by one, as tie_record's and add_units's failures are)
                gs::Primitive one = p;
                for (; bi < p.n; ++bi) {
                    tie_one(one, p, tie_of(p)->batch[p.b0 + bi]);
                    draw_inner(gs, one);
                }
                return;
            }
            const __m128i vib = _mm_set1_epi32(static_cast<int>(ib));
            std::uint32_t i = 0;
            if (unit == 8)
                for (; i + 4 <= nv; i += 4, ob += 32) {
                    const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vr + i));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(ob), _mm_unpacklo_epi32(vib, v));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(ob + 16), _mm_unpackhi_epi32(vib, v));
                }
            for (; i < nv; ++i, ob += unit) {
                const std::uint32_t r[3] = {ib, vr[i], 0u};
                std::memcpy(ob, r, unit);
            }
        }
        st_tie_gpu_ += p.n;
        return;
    }
    if (tie) {  // (tie.vert: per vertex its instance's record and its template's vertex)
        const mrp::TieDraw& d = *tie_of(p);
        const std::uint32_t ib = tie_record(d, tie_base(*d.t));
        if (ib == UINT32_MAX) {
            ++st_tie_cpu_why_[tie_of(p) != nullptr && tie_of(p)->t != nullptr && tie_of(p)->t->moby ? 1 : 0][3];
            ++st_tie_why_[3];
            draw_tie_cpu(gs, p);
            return;
        }
        const TiePlanRef& pr = tie_plan_ref(*d.t);
        const TieGroupRef& gr = pr.groups[p.group];
        const std::uint32_t n = gr.n, nv = 3 * n;
        const std::uint32_t unit = tie_unit();
        st_tie_single_ += !d.t->moby;
        const std::uint32_t* vr = pr.vref[flat ? 1 : 0].data() + gr.first;
        Slot& sl = slots_[slot_i_];
        const std::size_t chk0 = sl.tie_expect.size();
        const bool chk = tie_verify_ && chk0 + nv <= sl.tie_chk->size / 32;
        thread_local std::vector<gs::Vertex> ev;
        if (chk || tie_cov) mrp::tie_triangles(d, p.group, s.xyoffset, flat, ev);
        if (tie_cov && ev.size() != 3 * static_cast<std::size_t>(n)) {
            ++st_tie_why_[2];
            ++st_tie_cpu_why_[tie_of(p)->t != nullptr && tie_of(p)->t->moby ? 1 : 0][two_cover ? 1 : 2];
            draw_tie_cpu(gs, p);
            return;
        }
        // vertices [v0, v1) handed on, written in place (false: no room): per vertex its instance's record and its vertex (a moby
        // chunk's: its occurrence | ADC << 15) | its colour's << 16
        // (a clipping chunk drawn from its record's vertices: the triangles 0x00a's clipper rejects, MobyNativeChunk::cull, left out)
        const std::vector<std::uint32_t>* cull = d.native != nullptr && !d.native->cull.empty() ? &d.native->cull : nullptr;
        const std::uint32_t tri0 = gr.first / 3;
        auto culled = [&](std::uint32_t t) {
            const std::uint32_t x = tri0 + t;
            return x / 32 < cull->size() && (((*cull)[x / 32] >> (x % 32)) & 1u) != 0;
        };
        auto emit = [&](std::uint32_t v0, std::uint32_t v1) {
            if (v1 <= v0) return true;
            if (cull != nullptr) {
                std::uint32_t kept = 0;
                for (std::uint32_t v = v0; v < v1; v += 3) kept += culled(v / 3) ? 0 : 3;
                if (kept == 0) return true;
                auto* cb = static_cast<std::uint8_t*>(add_units(k, two ? &k2 : nullptr, kept, unit));
                if (cb == nullptr) return false;
                for (std::uint32_t v = v0; v < v1; v += 3) {
                    if (culled(v / 3)) continue;
                    for (std::uint32_t j = v; j < v + 3; ++j) {
                        const std::uint32_t r[3] = {ib, vr[j], chk ? static_cast<std::uint32_t>(chk0 + j + 1) : 0u};
                        std::memcpy(cb, r, unit);
                        cb += unit;
                    }
                }
                return true;
            }
            auto* ob = static_cast<std::uint8_t*>(add_units(k, two ? &k2 : nullptr, v1 - v0, unit));
            if (ob == nullptr) return false;
            if (unit == 8) {
                const __m128i vib = _mm_set1_epi32(static_cast<int>(ib));
                std::uint32_t i = v0;
                for (; i + 4 <= v1; i += 4, ob += 32) {
                    const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vr + i));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(ob), _mm_unpacklo_epi32(vib, v));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(ob + 16), _mm_unpackhi_epi32(vib, v));
                }
                for (; i < v1; ++i, ob += 8) {
                    const std::uint32_t r[2] = {ib, vr[i]};
                    std::memcpy(ob, r, 8);
                }
            } else {  // (checked: 12 bytes each, the check's index third)
                for (std::uint32_t v = v0; v < v1; ++v, ob += 12) {
                    const std::uint32_t r[3] = {ib, vr[v], chk ? static_cast<std::uint32_t>(chk0 + v + 1) : 0u};
                    std::memcpy(ob, r, 12);
                }
            }
            return true;
        };
        // (RAC2_MRP_MOBY_INDEXED, 1 by default; 0: as before) a moby's group drawn indexed too, its references once (the mobys' own path)
        static const bool moby_indexed = [] {
            const char* e = std::getenv(RAC_ENV("MRP_MOBY_INDEXED"));
            return e == nullptr || std::atoi(e) != 0;
        }();
        if (!tie_cov && cull == nullptr && !chk && unit == 8 && (!d.t->moby || moby_indexed) && tie_indexed()) {  // (RAC2_MRP_TIE_INDEXED: as
                                                                                                                 // the batches' above)
            const int f = flat ? 1 : 0;
            std::uint32_t* ix = nullptr;
            std::uint32_t vb0 = 0;
            auto* iob = static_cast<std::uint8_t*>(add_units_indexed(k, two ? &k2 : nullptr, gr.un[f], nv, ix, vb0));
            if (!tie_put_indexed(iob, ix, vb0, ib, pr.uref[f].data() + gr.ufirst[f], gr.un[f], pr.uidx[f].data() + gr.first, nv) && !emit(0, 3 * n)) return;
        } else if (!tie_cov) {
            if (!emit(0, 3 * n)) return;
        } else {
            // as a run's triangles: each checked against the batch's pixels (those with finite coordinates), the batch drawn first where
            // one is covered already; the triangles in between handed on together
            const int zmode = !zte || ztst == 1 || (k.pad & 1u) != 0 ? 0 : ztst == 2 ? 1 : 2;
            std::uint32_t pend = 0;
            for (std::uint32_t t = 0; t < n; ++t) {
                const gs::Vertex* v = &ev[3 * static_cast<std::size_t>(t)];
                const bool fin = finite(v, 3);
                if (fin && cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, false)) {
                    if (!emit(pend, 3 * t)) return;
                    pend = 3 * t;
                    flush_batch();
                    ++st_two_breaks_;
                }
                if (fin) cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, true);
            }
            if (!emit(pend, 3 * n)) return;
            ++st_tie_cov_;
        }
        if (chk) sl.tie_expect.insert(sl.tie_expect.end(), ev.begin(), ev.begin() + std::min<std::size_t>(ev.size(), 3 * static_cast<std::size_t>(n)));
        ++st_tie_gpu_;
        return;
    }
#endif  // RAC_GS_GPU_MRP
    // (a primitive reading its target -- gs_fetch / gs_dst.frag -- sees what the batch's earlier ones drew there only from another
    // draw: any pixel covered twice breaks the batch)
    const bool reads = (k.pad & 1u) != 0;
    const bool cov = (two_cover || reads) && !two_exact_ && !no_cover;
    const int zmode = !zte || ztst == 1 || reads ? 0 : ztst == 2 ? 1 : 2;
    if (p.type == 3) {  // (a run: its triangles in order, those with finite coordinates)
        const std::size_t n = p.v.size() / 3;
        if (cells && fst && !cov && !p.clip) {
            // (the glyph cells, as the sprites' above: each triangle -- half of a glyph's quad, its texels' box the quad's -- sampled only
            // inside the box of its texel coordinates; the two halves of a quad share it, so stay one batch)
            for (std::size_t t = 0; t < n; ++t) {
                const gs::Vertex* v = &p.v[3 * t];
                if (!finite(v, 3)) continue;
                float u0 = v[0].u, u1 = v[0].u, w0 = v[0].v, w1 = v[0].v;
                for (int i = 1; i < 3; ++i) u0 = std::min(u0, v[i].u), u1 = std::max(u1, v[i].u), w0 = std::min(w0, v[i].v), w1 = std::max(w1, v[i].v);
                const int x0 = static_cast<int>(std::floor(u0 + 0.001f)), x1 = static_cast<int>(std::ceil(u1 - 0.001f)) - 1;
                const int y0 = static_cast<int>(std::floor(w0 + 0.001f)), y1 = static_cast<int>(std::ceil(w1 - 0.001f)) - 1;
                GsDrawKey kt = k, k2t = k2;
                const bool in_tex = x0 >= 0 && y0 >= 0 && x1 >= x0 && y1 >= y0 && x1 < k.push.tsize[0] && y1 < k.push.tsize[1];
                if (in_tex && cell_vertex && cell_fits(x0, x1, y0, y1)) {  // (in the vertices: the run's glyphs one draw)
                    cell_code = cell_pack(x0, x1, y0, y1);
                    for (GsDrawKey* d : {&kt, &k2t}) d->push.filter |= kCellVertex;
                } else if (in_tex) {
                    for (GsDrawKey* d : {&kt, &k2t}) {
                        d->push.tsize[2] = d->push.tsize[3] = 2;
                        d->push.region[0] = x0, d->push.region[1] = x1, d->push.region[2] = y0, d->push.region[3] = y1;
                    }
                }
                GsVertex* o = add(kt, two ? &k2t : nullptr, 3);
                if (o == nullptr) return;
                for (int i = 0; i < 3; ++i) {
                    put(o[i], v[i], flat ? v[2] : v[i]);
                    if ((kt.push.filter & kCellVertex) != 0) o[i].fog = std::bit_cast<float>(cell_code);
                }
            }
            return;
        }
        if (p.clip && two) {
            // (the MRP's sky with AFAIL: each triangle's two halves in the GS's order, one triangle after the other -- its shells'
            // triangles overlap and blend; the two halves of the whole run, as a 3D batch draws them, put a band's faded edge behind
            // what it covers)
            for (std::size_t t = 0; t < n; ++t) {
                GsVertex* o = add(k, &k2, 3);
                if (o == nullptr) return;
                for (int i = 0; i < 3; ++i) put(o[i], p.v[3 * t + i], flat ? p.v[3 * t + 2] : p.v[3 * t + i]);
                flush_batch();
            }
            return;
        }
        if (!cov) {
            std::size_t m = 0;
            for (std::size_t t = 0; t < n; ++t) m += finite(&p.v[3 * t], 3) ? 1 : 0;
            GsVertex* o = add(k, two ? &k2 : nullptr, static_cast<std::uint32_t>(3 * m));
            if (o == nullptr) return;
            for (std::size_t t = 0; t < n; ++t) {
                const gs::Vertex* v = &p.v[3 * t];
                if (!finite(v, 3)) continue;
                for (int i = 0; i < 3; ++i) put(*o++, v[i], flat ? v[2] : v[i]);
            }
            return;
        }
        for (std::size_t t = 0; t < n; ++t) {
            const gs::Vertex* v = &p.v[3 * t];
            if (!finite(v, 3)) continue;
            if (cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, false)) {  // (a pixel the batch covers already: the batch drawn first)
                flush_batch();
                ++st_two_breaks_;
            }
            GsVertex* o = add(k, two ? &k2 : nullptr, 3);
            if (o == nullptr) return;
            for (int i = 0; i < 3; ++i) put(o[i], v[i], flat ? v[2] : v[i]);
            cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, true);
        }
        return;
    }
    if (cov && cover(p.type, p.v.data(), p.v.size(), sx0, sy0, sx1, sy1, zmode, false)) {  // (a pixel the batch covers already: the batch drawn first)
        flush_batch();
        ++st_two_breaks_;
    }
    switch (p.type) {
    case 6: {
        const gs::Vertex& v0 = p.v[0];
        const gs::Vertex& v1 = p.v[1];
        const gs::Vertex& l = v0.x <= v1.x ? v0 : v1;
        const gs::Vertex& r = v0.x <= v1.x ? v1 : v0;
        const gs::Vertex& t = v0.y <= v1.y ? v0 : v1;
        const gs::Vertex& b = v0.y <= v1.y ? v1 : v0;
        auto corner = [&](GsVertex& o, const gs::Vertex& hx, const gs::Vertex& vy) {
            gs::Vertex c = v1;
            c.x = hx.x;
            c.u = hx.u;
            c.s = hx.s;
            c.y = vy.y;
            c.v = vy.v;
            c.t = vy.t;
            put(o, c, v1);
        };
        GsVertex* o = add(k, two ? &k2 : nullptr, 6);
        if (o == nullptr) return;
        corner(o[0], l, t);
        corner(o[1], r, t);
        corner(o[2], l, b);
        corner(o[3], r, t);
        corner(o[4], r, b);
        corner(o[5], l, b);
        break;
    }
    default: {  // lines and points: one pixel wide quads
        const gs::Vertex& v0 = p.v[0];
        const gs::Vertex& v1 = p.type == 0 ? p.v[0] : p.v[1];
        const bool xmajor = std::fabs(v1.x - v0.x) >= std::fabs(v1.y - v0.y);
        const float ox = xmajor ? 0.0f : 1.0f, oy = xmajor ? 1.0f : 0.0f;
        gs::Vertex a = v0, b = v1, c = v0, d = v1;
        if (p.type == 0) {
            b.x += 1.0f;
            d.x += 1.0f;
            c.y += 1.0f;
            d.y += 1.0f;
        } else {
            c.x += ox;
            c.y += oy;
            d.x += ox;
            d.y += oy;
        }
        GsVertex* o = add(k, two ? &k2 : nullptr, 6);
        if (o == nullptr) return;
        const gs::Vertex& last = p.type == 0 ? v0 : v1;
        put(o[0], a, flat ? last : a);
        put(o[1], b, flat ? last : b);
        put(o[2], c, flat ? last : c);
        put(o[3], b, flat ? last : b);
        put(o[4], d, flat ? last : d);
        put(o[5], c, flat ? last : c);
        break;
    }
    }
    if (cov) cover(p.type, p.v.data(), p.v.size(), sx0, sy0, sx1, sy1, zmode, true);
}

// a run's triangles drawn one by one
void GsCore::draw_split(gs::Gs& gs, const gs::Primitive& p) {
    gs::Primitive& o = one_;
    o.type = 3;
    o.st = p.st;
    o.tex = p.tex;
    o.tex_frame = p.tex_frame;
    o.mip_lo = p.mip_lo;
    o.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        o.mip_tex0[l] = p.mip_tex0[l];
        o.mip_tex[l] = p.mip_tex[l];
    }
    o.vu = p.vu;
    o.marks = p.marks;  // (rac2's moby, wide, sub, fx, fx_id: the game's marks)
    o.vu_start = p.vu_start;
    o.clip = p.clip;
    for (std::size_t t = 0; t + 3 <= p.v.size(); t += 3) {
        o.v.assign(p.v.begin() + static_cast<std::ptrdiff_t>(t), p.v.begin() + static_cast<std::ptrdiff_t>(t + 3));
        draw(gs, o);
    }
    o.tex.reset();
    for (auto& m : o.mip_tex) m.reset();
}

void GsCore::upload(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                  std::uint32_t h) {
    if (!ghosts_.empty() && h != 0) upload_ghosts(gs, bp, bw, psm, x, y, w, h);
    if ((rts_.empty() && mrp_targets_.empty()) || h == 0) return;
    // the transfer's blocks: [lo, hi) of the local memory
    const auto [lo, hi] = gs::transfer_bytes(bp, bw, psm, x, y, w, h);
    auto mark = [&](Rt& rt) {
        if (rt.rows == 0 || rt.lo() >= hi || rt.hi() <= lo) return;
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        const std::uint32_t y0 = (std::max(lo, rt.lo()) - rt.lo()) / row_bytes * pr;
        const std::uint32_t y1 = std::min(rt.rows, (std::min(hi, rt.hi()) - rt.lo() + row_bytes - 1) / row_bytes * pr);
        if (y1 <= y0) return;
        if (cur_rt_ == &rt) {  // what was drawn before goes first
            flush_batch();
            end_rendering();
        }
        if (rt.pend_hi > rt.pend_lo) {
            rt.pend_lo = std::min(rt.pend_lo, y0);
            rt.pend_hi = std::max(rt.pend_hi, y1);
        } else {
            rt.pend_lo = y0;
            rt.pend_hi = y1;
        }
        rt.copy_valid = false;
    };
    for (auto& r : rts_) mark(*r);
    if (mrp_)
        for (auto& [fbp, mt] : mrp_targets_)
            if (mt.rt != nullptr) mark(*mt.rt);
}

void GsCore::store(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm) {
    if (!ghosts_.empty()) {  // (the transfer's bytes: the ghosts' pages there into the memory)
        const std::uint64_t pos = gs.reg(0x51), rg = gs.reg(0x52);
        const auto [lo, hi] = gs::transfer_bytes(bp, bw, psm, bits(pos, 0, 11), bits(pos, 16, 11), bits(rg, 0, 12), bits(rg, 32, 12));
        settle_why_ = "a store";
        if (hi > lo) settle(gs, lo, hi);
        else settle(gs, 0, kVram);
    }
    Rt* rt = mrp_source(rt_at(bp * 256));
    if (rt == nullptr || !rt->gpu_dirty) return;
    MrpTarget* mt = nullptr;
    if (mrp_)
        if (auto it = mrp_targets_.find(rt->fbp); it != mrp_targets_.end() && it->second.rt.get() == rt) mt = &it->second;
    const bool preserve = mt || (!mrp_ && scale_ > 1 && hooks().preserve_scaled_store(rt->fbp));
    if (preserve) {
        if (mt) mrp_look(*mt);
        flush_batch();
        end_rendering();
        apply_pending(gs, *rt);
        const auto h = mt ? rt->color->h : std::min(rt->color->h, rt->rows * static_cast<std::uint32_t>(scale_));
        if (!rt->snap || rt->snap->h != h || rt->snap->w != rt->color->w) {
            trash(rt->snap);
            rt->snap = dev_->make_image(GsImageKind::Copy, rt->color->w, h);
        }
        rt->snap_bytes.clear();
        if (rt->snap) dev_->copy_image(rt->color, GsRect{0, 0, rt->color->w, h}, rt->snap, 0, 0);
    }
    download(gs, *rt);
    if (preserve && rt->snap && rt->hi() > rt->lo() && rt->hi() <= mem_.size())
        rt->snap_bytes.assign(mem_.data() + rt->lo(), mem_.data() + rt->hi());
}

// An image published as a picture, no longer wanted: the window may be about to sample it, or its own frames in flight do, which the
// slots' fences do not say (a Vulkan device lost on NVIDIA when the picture's size changed)
void GsCore::trash_picture(Present& p) {
    if (p.img != nullptr) old_pictures_.push_back({p.img, std::move(p.hold), serial_});
    p.img = nullptr;
    p.hold = nullptr;
}

void GsCore::free_old_pictures() {
    std::erase_if(old_pictures_, [&](OldPicture& o) {
        if (o.serial > completed_ || (o.hold != nullptr && o.hold.use_count() > 1)) return false;
        std::atomic_thread_fence(std::memory_order_acquire);  // (after the last user let go)
        destroy_image(o.img);
        return true;
    });
}

// The ring's next holder whose image nobody uses; all of them used (a window behind by a ring of pictures): one more, up to a limit
GsCore::Present* GsCore::free_holder(std::vector<Present*>& ring, std::size_t& next) {
    for (std::size_t i = 0; ring.size() >= kPresent && i < ring.size(); ++i) {
        Present* p = ring[(next + i) % ring.size()];
        if (p->used()) continue;
        std::atomic_thread_fence(std::memory_order_acquire);
        next = (next + i + 1) % ring.size();
        return p;
    }
    if (ring.size() >= kPresentMost) return nullptr;
    present_.push_back(std::make_unique<Present>());
    ring.push_back(present_.back().get());
    next = 0;
    return ring.back();
}

GsCore::Present* GsCore::present_target(std::uint32_t w, std::uint32_t h) {
    // (the ring's holders kept, their images of another size given up: a new set at each window size had grown the GPU's memory
    // with the session)
    for (Present* q : ring_)
        if (q->img != nullptr && (q->img->w != w || q->img->h != h)) trash_picture(*q);
    Present* p = free_holder(ring_, ring_next_);
    if (p == nullptr) return nullptr;
    if (p->img == nullptr) p->img = dev_->make_image(GsImageKind::Present, w, h);
    return p->img != nullptr ? p : nullptr;
}

// The MRP's 2D target shown as it is: its image to the next holder of the ring, the holder's (published kPresent pictures ago, as a
// copy's would be overwritten now) to the target, which its next draw clears (MrpTarget::shown). Saves the copy of the picture, 0.6 ms
// a vsync at 5120 x 1440. The image is the target's, its rows past the picture's shown by none (GpuPicture::v1).
GsCore::Present* GsCore::present_view(MrpTarget& t) {
    Rt& m = *t.rt;
    if (t.spare != nullptr) return nullptr;  // (not drawn since its last: present_view is for a drawn target)
    for (Present* q : vring_)
        if (q->img != nullptr && (q->img->w != m.color->w || q->img->h != m.color->h)) trash_picture(*q);
    Present* p = free_holder(vring_, vring_next_);
    if (p == nullptr) return nullptr;
    if (p->img == nullptr) p->img = dev_->make_image(GsImageKind::MrpTarget, m.color->w, m.color->h);
    if (p->img == nullptr) return nullptr;
    static bool said = false;
    if (!said) {
        said = true;
        std::fprintf(stderr, "[mrp] the picture shown: its target's image itself, %ux%u (no copy)\n", m.color->w, m.color->h);
    }
    t.spare = p->img;
    p->img = m.color;
    return p;
}

// (present_view) the target's own image again, the picture's left to it: copied in first when its pixels are still wanted
void GsCore::mrp_unshare(MrpTarget& t, bool keep) {
    if (t.spare == nullptr || t.rt == nullptr) return;
    Rt& m = *t.rt;
    if (keep) {
        flush_batch();
        end_rendering();
        dev_->copy_image(m.color, GsRect{0, 0, m.color->w, m.color->h}, t.spare, 0, 0);
    }
    if (!dev_->sampled(m.color)) {  // (copied from, here or by store(): the picture's from now on, as the window samples it)
        flush_batch();
        end_rendering();
        dev_->present_end(m.color);
    }
    m.color = t.spare;
    t.spare = nullptr;
    if (!keep) {
        m.copy_valid = false;
        m.dirty.clear();
        m.a_forget();
    }
}

void GsCore::publish(Present* p, std::uint32_t w, std::uint32_t h) {
    if (p != nullptr && p->img == nullptr) p = nullptr;
    if (p != nullptr && p->hold == nullptr) p->hold = std::make_shared<char>();
    std::lock_guard<std::mutex> lock(pic_m_);
    latest_.hold = p != nullptr ? p->hold : nullptr;
    latest_.handle = p != nullptr ? dev_->picture(p->img) : nullptr;
    latest_.w = static_cast<int>(w);
    latest_.h = static_cast<int>(h);
    latest_.v1 = p != nullptr && p->img->h > h ? static_cast<float>(h) / static_cast<float>(p->img->h) : 1.0f;
}

// A new resolution: every target's pixels to the local memory, the targets and depth buffers dropped; the next draws make
// them again at the new size, from the local memory (the depth buffers cleared: a frame drawn from here on clears its own)
void GsCore::rescale(gs::Gs& gs, int n) {
    flush_batch();
    end_rendering();
    settle(gs, 0, kVram);
    while (!rts_.empty()) drop_rt(gs, rts_.size() - 1);
    cur_depth_ = nullptr;
    for (auto& [k, d] : depths_) trash(d);
    depths_.clear();
    scale_ = n;
    std::fprintf(stderr, "[%s] scale %d\n", tag_, scale_);
}

void GsCore::vsync_capture(gs::Gs& gs, const gs::Pcrtc& crtc, gs::TexImage* capture) {
    ++vsyncs_;
    if (vsyncs_ - look_marked_ == 8) dev_->casters_forget();  // (no frame marked any more)
    pp_end();
    flush_batch();
    end_rendering();
    static const char* const scale_at = std::getenv(RAC_ENV("SCALE_AT"));  // (testing) <vsync>:<n>: set_scale(n) at that vsync
    if (scale_at != nullptr && std::strtoull(scale_at, nullptr, 10) == vsyncs_)
        if (const char* c = std::strchr(scale_at, ':')) set_scale(std::atoi(c + 1));
    if (const int n = want_scale_.exchange(0); n != 0 && n != scale_) rescale(gs, n);
    Present* shown = nullptr;
    std::uint32_t pw = 0, ph = 0;
    float aspect = 4.0f / 3.0f;  // (the picture's shape on the television: the widened view's wider)
    const bool en1 = bits(crtc.pmode, 0, 1) != 0, en2 = bits(crtc.pmode, 1, 1) != 0;
    if (en1 || en2) {
        const std::uint64_t fb = en1 ? crtc.dispfb1 : crtc.dispfb2, disp = en1 ? crtc.display1 : crtc.display2;
        const std::uint32_t fbp = bits(fb, 0, 9) * 32;
        const int dbx = static_cast<int>(bits(fb, 32, 11)), dby = static_cast<int>(bits(fb, 43, 11));
        const int magh = static_cast<int>(bits(disp, 23, 4)) + 1, magv = static_cast<int>(bits(disp, 27, 2)) + 1;
        int w = (static_cast<int>(bits(disp, 32, 12)) + 1) / magh, h = (static_cast<int>(bits(disp, 44, 11)) + 1) / magv;
        if (bits(crtc.smode2, 0, 1) != 0 && bits(crtc.smode2, 1, 1) != 0) h /= 2;
        Rt* rt = nullptr;
        for (auto& r : rts_)
            if (r->fbp == fbp && r->rows != 0) rt = r.get();
        if (w > 0 && h > 0 && w <= 2048 && h <= 2048) {
            if (mrp_) {  // (the MRP's frame: its targets' scale, the window's picture box over the display's; a new box once it holds)
                static const char* const out_env = std::getenv(RAC_ENV("MRP_OUTPUT"));  // (testing, no window: <w>x<h>)
                if (out_env != nullptr)
                    if (const char* x = std::strchr(out_env, 'x')) set_output_size(std::atoi(out_env), std::atoi(x + 1));
                static const char* const pc_env = std::getenv(RAC_ENV("MRP_RENDER_SCALE"));  // (testing, no window: the Render Resolution, percent)
                if (pc_env != nullptr) set_render_scale(static_cast<float>(std::atoi(pc_env)) / 100.0f);
                const std::uint32_t pc = want_pc_.load();
                const std::uint64_t out = (want_out_.load() | static_cast<std::uint64_t>(w) << 32 | static_cast<std::uint64_t>(h) << 48) ^ static_cast<std::uint64_t>(pc) << 56;
                if (out != mrp_out_new_) {
                    mrp_out_new_ = out;
                    mrp_out_since_ = vsyncs_;
                }
                if ((out & 0xffffffff) != 0 && out != mrp_out_ && (mrp_out_ == 0 || vsyncs_ - mrp_out_since_ >= 15)) {
                    mrp_out_ = out;
                    mrp_sx_ = std::clamp(static_cast<float>(out & 0xffff) / static_cast<float>(w), 0.25f, 16.0f);
                    mrp_sy_ = std::clamp(static_cast<float>(out >> 16 & 0xffff) / static_cast<float>(h), 0.25f, 16.0f);
                    mrp_pc_ = static_cast<float>(pc) / 100.0f;
                    // (the MRP's 2D: the targets that are not the MRP's -- the menus' pictures the game draws and then draws onto the
                    // screen, the frames the MRP does not draw -- at the window's height over the frame's, rounded up, as rac1-native's
                    // (4 at 1440 lines): at the replica's whole multiple of 448 lines a menu drawn into a target and scaled onto a 5120 x
                    // 1440 window was pixelated. RAC2_MRP_RT_SCALE=<n> (testing) another)
                    if (mrp_2d_rac1_) {
                        static const char* const rt_env = std::getenv(RAC_ENV("MRP_RT_SCALE"));
                        const int n = rt_env != nullptr ? std::clamp(std::atoi(rt_env), 1, 8)
                                                        : std::clamp(static_cast<int>(std::ceil(mrp_sy_ - 0.001f)), 1, 4);
                        if (n != scale_) want_scale_.store(n);
                    }
                    std::fprintf(stderr, "[mrp] its frame at %ux%u (the display's %dx%d: %.3f x %.3f), its 3D at %u %%\n", static_cast<unsigned>(out & 0xffff),
                                 static_cast<unsigned>(out >> 16 & 0xffff), w, h, mrp_sx_, mrp_sy_, pc);
                }
            }
            // (the MRP's frame: its target for this frame buffer, when drawn since it was last shown, is the picture)
            MrpTarget* mrp_shown = nullptr;
            if (mrp_)
                if (auto mt = mrp_targets_.find(fbp); mt != mrp_targets_.end() && mt->second.rt != nullptr && mt->second.drawn && !mt->second.shown)
                    mrp_shown = &mt->second;
            // (the MRP's frame: a buffer it draws shown again -- the game's 30 frames a second, each shown 2 vsyncs --: its
            // last picture again, not the replica's, which has no 3D)
            bool mrp_again = false;
            if (mrp_ && mrp_shown == nullptr && mrp_last_ != nullptr && mrp_last_fbp_ == fbp)
                if (auto mt = mrp_targets_.find(fbp); mt != mrp_targets_.end() && mt->second.drawn) mrp_again = true;
            if (mrp_again) {
                // A previously published image can already be sampled by
                // the window. Wait for a fresh frame before reading it.
                if (capture) *capture = {};
                capture = nullptr;
                shown = mrp_last_;
                pw = mrp_last_w_;
                ph = mrp_last_h_;
                ++st_mrp_again_;
            } else if (rt != nullptr) {
                apply_pending(gs, *rt);
                if (mrp_shown != nullptr) mrp_look(*mrp_shown);
                if (mrp_shown != nullptr) apply_pending(gs, *mrp_shown->rt);
                // the picture's size: the replica's; the MRP's (its shown target's scale, or the scale its next ones take)
                const float px = mrp_shown != nullptr ? mrp_shown->rt->sx : mrp_sx_ > 0 ? mrp_sx_ : static_cast<float>(scale_);
                const float py = mrp_shown != nullptr ? mrp_shown->rt->sy : mrp_sy_ > 0 ? mrp_sy_ : static_cast<float>(scale_);
                // (the widened view: the display's rectangle and the target's margins; none with the MRP's frame)
                const int wide = mrp_shown == nullptr ? w + 2 * static_cast<int>(rt->mx) : w;
                aspect = 4.0f / 3.0f * static_cast<float>(wide) / static_cast<float>(w);
                pw = static_cast<std::uint32_t>(std::lround(static_cast<float>(wide) * px));
                ph = static_cast<std::uint32_t>(std::lround(static_cast<float>(h) * py));
                // (the MRP's target the picture itself, present_view: at the picture's place and width, as tall or taller, a device whose
                // window samples its top rows. RAC2_MRP_PRESENT_VIEW=0: copied, as before)
                static const bool view_on = [] {
                    const char* e = std::getenv(RAC_ENV("MRP_PRESENT_VIEW"));
                    return e == nullptr || std::atoi(e) != 0;
                }();
                static const bool clear_shown = std::getenv(RAC_ENV("MRP_CLEAR_SHOWN")) != nullptr;
                Present* view = nullptr;
                if (view_on && caps_.present_view && !clear_shown && mrp_shown != nullptr && dbx == 0 && dby == 0 && w * scale_ <= static_cast<std::int32_t>(rt->color->w) &&
                    h * scale_ <= static_cast<std::int32_t>(rt->color->h) && mrp_shown->rt->color->w == pw && mrp_shown->rt->color->h >= ph)
                    view = present_view(*mrp_shown);
                shown = view != nullptr ? view : present_target(pw, ph);
                mrp_last_ = mrp_shown != nullptr ? shown : nullptr;  // (a picture of the replica's: none to show again)
                mrp_last_fbp_ = fbp;
                mrp_last_w_ = pw;
                mrp_last_h_ = ph;
                if (shown != nullptr) {
                    pass_outside(2, rt);
                    const std::int32_t sx = dbx * scale_, sy = dby * scale_;
                    const std::int32_t cw = std::min(wide * scale_, static_cast<std::int32_t>(rt->color->w) - sx);
                    const std::int32_t ch = std::min(h * scale_, static_cast<std::int32_t>(rt->color->h) - sy);
                    // (the MRP's region, at its scale: when it covers the picture, the picture is not cleared first; RAC2_MRP_CLEAR_SHOWN=1, testing:
                    // always)
                    std::int32_t mx = 0, my = 0, mw = 0, mh = 0;
                    if (mrp_shown != nullptr) {
                        const Rt& m = *mrp_shown->rt;
                        mx = static_cast<std::int32_t>(std::lround(static_cast<float>(dbx) * m.sx));
                        my = static_cast<std::int32_t>(std::lround(static_cast<float>(dby) * m.sy));
                        mw = std::min(static_cast<std::int32_t>(pw), static_cast<std::int32_t>(m.color->w) - mx);
                        mh = std::min(static_cast<std::int32_t>(ph), static_cast<std::int32_t>(m.color->h) - my);
                    }
                    const bool covered = cw > 0 && ch > 0 && mrp_shown != nullptr && mw >= static_cast<std::int32_t>(pw) && mh >= static_cast<std::int32_t>(ph);
                    if (view != nullptr) {
                        mrp_shown->shown = true;
                        dev_->present_end(shown->img);
                    } else if (mrp_shown == nullptr && !mrp_) {  // (the replica's picture as it is)
                        dev_->present_copy(rt->color, shown->img, sx, sy, std::max(std::min(cw, static_cast<std::int32_t>(pw)), 0),
                                           std::max(std::min(ch, static_cast<std::int32_t>(ph)), 0));
                    } else {
                        dev_->present_begin(shown->img, clear_shown || !covered);
                        if (cw > 0 && ch > 0 && mrp_shown != nullptr) {
                            Rt& m = *mrp_shown->rt;
                            mrp_shown->shown = true;
                            if (mw > 0 && mh > 0)
                                dev_->copy_image(m.color, GsRect{mx, my, static_cast<std::uint32_t>(mw), static_cast<std::uint32_t>(mh)}, shown->img, 0, 0);
                        } else if (cw > 0 && ch > 0 && (pw != static_cast<std::uint32_t>(w * scale_) || ph != static_cast<std::uint32_t>(h * scale_))) {
                            ++st_mrp_replica_;
                            // (the replica's picture in the MRP's size: scaled)
                            dev_->blit_image(rt->color, GsRect{sx, sy, static_cast<std::uint32_t>(cw), static_cast<std::uint32_t>(ch)}, shown->img,
                                             GsRect{0, 0, static_cast<std::uint32_t>(static_cast<std::int64_t>(cw) * pw / (w * scale_)),
                                                    static_cast<std::uint32_t>(static_cast<std::int64_t>(ch) * ph / (h * scale_))},
                                             true);
                        } else if (cw > 0 && ch > 0) {
                            dev_->copy_image(rt->color, GsRect{sx, sy, static_cast<std::uint32_t>(cw), static_cast<std::uint32_t>(ch)}, shown->img, 0, 0);
                        }
                        dev_->present_end(shown->img);
                    }
                    if (mrp_ && mrp_fit_[0] >= 64) {  // (the MRP's frame: this frame's fit of Z against q, for the next's EE 3D)
                        const double n = mrp_fit_[0], d = n * mrp_fit_[3] - mrp_fit_[1] * mrp_fit_[1];
                        if (d > 0) {
                            const double b = (n * mrp_fit_[4] - mrp_fit_[1] * mrp_fit_[2]) / d, a = (mrp_fit_[2] - b * mrp_fit_[1]) / n;
                            if (b > 0 && std::isfinite(a) && std::isfinite(b)) {
                                mrp_za_ = a;
                                mrp_zb_ = b;
                                mrp_zfit_ = true;
                            }
                        }
                    }
                    std::fill(std::begin(mrp_fit_), std::end(mrp_fit_), 0.0);
                    // (RAC2_MRP_STATS: every 300 vsyncs, the MRP frame's primitives and its fit)
                    static const bool mrp_stats = std::getenv(RAC_ENV("MRP_STATS")) != nullptr;
                    if (mrp_ && vsyncs_ % 300 == 0) {  // (published for the debug tools, printed with RAC2_MRP_STATS)
                        g_gs_stats.mrp_draws = st_mrp_draws_, g_gs_stats.mrp_3d = st_mrp_3d_, g_gs_stats.mrp_eez = st_mrp_eez_;
                        g_gs_stats.mrp_again = st_mrp_again_, g_gs_stats.mrp_replica = st_mrp_replica_, g_gs_stats.mrp_vsync = vsyncs_;
                        if (mrp_stats) {
                            std::fprintf(stderr, "[mrp] vsync %llu: %llu primitives into its targets (%llu 3D, %llu the EE's 3D, the rest 2D); Z = %.6g + %.6g q%s; "
                                         "pictures shown again %llu, the replica's %llu; 3D textures: %llu full, %llu the GS's; groups of type 9 on the CPU: the world's %llu %llu %llu %llu, the mobys' %llu %llu %llu %llu\n",
                                         static_cast<unsigned long long>(vsyncs_), static_cast<unsigned long long>(st_mrp_draws_),
                                         static_cast<unsigned long long>(st_mrp_3d_), static_cast<unsigned long long>(st_mrp_eez_), mrp_za_, mrp_zb_,
                                         mrp_zfit_ ? "" : " (no fit yet)", static_cast<unsigned long long>(st_mrp_again_),
                                         static_cast<unsigned long long>(st_mrp_replica_), static_cast<unsigned long long>(st_mrp_full_),
                                         static_cast<unsigned long long>(st_mrp_gs_tex_), static_cast<unsigned long long>(st_tie_cpu_why_[0][0]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[0][1]), static_cast<unsigned long long>(st_tie_cpu_why_[0][2]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[0][3]), static_cast<unsigned long long>(st_tie_cpu_why_[1][0]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[1][1]), static_cast<unsigned long long>(st_tie_cpu_why_[1][2]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[1][3]));
                        }
                        if (mrp_stats && mrp::world_native_on())
                            std::fprintf(stderr, "[mrp-world] vsync %llu: world groups' textures: %llu decodes given their class's, %llu not of its sizes; checked: %llu the same, %llu different\n",
                                         static_cast<unsigned long long>(vsyncs_), static_cast<unsigned long long>(st_cls_tex_[0]),
                                         static_cast<unsigned long long>(st_cls_tex_[1]), static_cast<unsigned long long>(st_cls_tex_[2]),
                                         static_cast<unsigned long long>(st_cls_tex_[3]));
                        if (mrp_stats && mrp::world_native_on())
                            std::fprintf(stderr, "[mrp-world]   ties: %llu given, %llu not of its sizes, %llu different; shrubs: %llu, %llu, %llu\n",
                                         static_cast<unsigned long long>(st_cls_kind_[0][0]), static_cast<unsigned long long>(st_cls_kind_[0][1]),
                                         static_cast<unsigned long long>(st_cls_kind_[0][2]), static_cast<unsigned long long>(st_cls_kind_[1][0]),
                                         static_cast<unsigned long long>(st_cls_kind_[1][1]), static_cast<unsigned long long>(st_cls_kind_[1][2]));
                        if (mrp_stats && tfrag_ != nullptr) tfrag_->report(vsyncs_);
                        std::fill(&st_tie_cpu_why_[0][0], &st_tie_cpu_why_[0][0] + 8, 0);
                        st_mrp_draws_ = st_mrp_3d_ = st_mrp_eez_ = st_mrp_again_ = st_mrp_replica_ = st_mrp_full_ = st_mrp_gs_tex_ = 0;
                    }
                    if (mrp_ && !prog_stats_.empty() && vsyncs_ % 600 == 0) {
                        for (const auto& [h, ps] : prog_stats_)
                            std::fprintf(stderr, "[mrp] program %016llx: %llu primitives (%llu Z tested, %llu Z written); Q / Q(Z) %.4f over %llu vertices; %llu sprites, "
                                                 "their shape on the screen %.3f\n",
                                         static_cast<unsigned long long>(h), static_cast<unsigned long long>(ps.prims), static_cast<unsigned long long>(ps.zte),
                                         static_cast<unsigned long long>(ps.zwrite), ps.verts != 0 ? ps.ratio / static_cast<double>(ps.verts) : 0.0,
                                         static_cast<unsigned long long>(ps.verts), static_cast<unsigned long long>(ps.sprites),
                                         ps.sprites != 0 ? std::exp(ps.log_aspect / static_cast<double>(ps.sprites)) : 0.0);
                        prog_stats_.clear();
                    }
                    if (mrp_) mrp_shown_fbps_.insert(fbp);  // (this frame buffer's primitives the MRP's from now on)
                    // (testing, RAC2_DUMP_PICTURE=<dir>: the published picture every RAC2_DUMP_EVERY-th vsync, as a PPM)
                    static const char* const pic_env = std::getenv(RAC_ENV("DUMP_PICTURE"));  // (RAC2_DUMP_FROM: from that vsync)
                    const char* pic_dir = pic_env;
                    static const long pic_every = std::getenv(RAC_ENV("DUMP_EVERY")) != nullptr ? std::max(1L, std::atol(std::getenv(RAC_ENV("DUMP_EVERY")))) : 60;
                    static const unsigned long long pic_from = std::getenv(RAC_ENV("DUMP_FROM")) != nullptr ? std::strtoull(std::getenv(RAC_ENV("DUMP_FROM")), nullptr, 10) : 0;
                    if (vsyncs_ < pic_from) pic_dir = nullptr;
                    const std::uint64_t pic_bytes = std::uint64_t{shown->img->w} * shown->img->h * 4;  // (the whole image: present_view's taller)
                    if (pic_dir != nullptr && vsyncs_ % static_cast<std::uint64_t>(pic_every) == 0 && pic_bytes > readback_->size) {
                        flush_wait();  // (a larger picture: a larger buffer)
                        destroy_buffer(readback_);
                        readback_ = dev_->make_buffer(GsBufferKind::Readback, pic_bytes);
                        if (readback_ == nullptr) std::fprintf(stderr, "[%s] the readback buffer could not be made\n", tag_);
                    }
                    if (pic_dir != nullptr && readback_ != nullptr && vsyncs_ % static_cast<std::uint64_t>(pic_every) == 0 && pic_bytes <= readback_->size) {
                        dev_->read_image(shown->img, readback_);
                        flush_wait();
                        char path[512];
                        std::snprintf(path, sizeof path, "%s/picture_%llu.ppm", pic_dir, static_cast<unsigned long long>(vsyncs_));
                        if (std::FILE* f = std::fopen(path, "wb")) {
                            std::fprintf(f, "P6\n%u %u\n255\n", pw, ph);
                            const auto* px = reinterpret_cast<const std::uint8_t*>(readback_->ptr);
                            for (std::uint32_t y = 0; y < ph; ++y)
                                for (std::uint32_t x = 0; x < pw; ++x) std::fwrite(px + 4 * (std::size_t{y} * shown->img->w + x), 1, 3, f);
                            std::fclose(f);
                        }
                        dev_->present_end(shown->img);
                    }
                }
            } else {  // a frame the GPU never drew: the local memory's
                mrp_last_ = nullptr;
                settle_why_ = "a frame shown from the memory";
                settle(gs, 0, kVram);
                std::vector<std::uint32_t> rgba;
                int rw = 0, rh = 0;
                if (gs::read_display(gs, crtc, rgba, rw, rh)) {
                    pw = static_cast<std::uint32_t>(rw);
                    ph = static_cast<std::uint32_t>(rh);
                    shown = present_target(pw, ph);
                    GsBuffer* buf;
                    std::uint64_t off;
                    std::uint8_t* dst = shown != nullptr ? stage(static_cast<std::uint64_t>(pw) * ph * 4, buf, off) : nullptr;
                    if (dst != nullptr) {
                        std::memcpy(dst, rgba.data(), static_cast<std::size_t>(pw) * ph * 4);
                        dev_->present_upload(shown->img, buf, off);
                    } else {
                        shown = nullptr;
                    }
                }
            }
        }
    }
    if (capture) {
        // Read only the visible rows. A present_view may be taller than
        // the display. Unit scale bypasses the GS memory downsample.
        *capture = {};
        if (shown && shown->img && pw && ph && pw <= shown->img->w && ph <= shown->img->h) {
            const std::uint64_t bytes = std::uint64_t{pw} * ph * 4;
            GsBuffer* extra = nullptr;
            GsBuffer* dst = readback_;
            if (!dst || bytes > dst->size) dst = extra = dev_->make_buffer(GsBufferKind::Readback, bytes);
            if (dst && dst->ptr) {
                dev_->read_rows(shown->img, shown->img, pw, 0, ph, 1.0f, 1.0f, dst);
                dev_->present_end(shown->img);
                flush_wait();
                capture->w = static_cast<int>(pw);
                capture->h = static_cast<int>(ph);
                capture->px.resize(static_cast<std::size_t>(pw) * ph);
                std::memcpy(capture->px.data(), dst->ptr, bytes);
            }
            destroy_buffer(extra);
        }
    }
    for (auto& [fbp, t] : mrp_targets_) t.ao_done = false;  // (the ambient occlusion: once a vsync)
    pass_outside(0, nullptr);
    submit_slot();
    publish(shown, pw, ph);
    slot_i_ = (slot_i_ + 1) % kSlots;
    begin_slot();
    if (ex_ != nullptr) {
        ex_->picture_aspect(aspect);
        // (the widened view: another shape from the next frame on, the targets made again, their pixels through the local memory)
        const float wn = std::clamp(ex_->widen(), 1.0f, 3.0f);
        if (wn != widen_) {
            settle(gs, 0, kVram);
            while (!rts_.empty()) drop_rt(gs, rts_.size() - 1);
            widen_ = wn;
        }
    }
    dev_->pass_vsync(
        vsyncs_,
        [](std::uint64_t k) {
            static const char* const kinds[] = {"?", "world ties, shrubs", "mobys", "tfrags", "VU1, other", "effects", "EE, not sprites", "EE sprites", "sky",
                                                "EE, not sprites, the depth only", "EE, not sprites, DATE", "EE, not sprites, blended",
                                                "EE full-screen, untextured", "EE full-screen, blended", "EE full-screen, DATE", "EE full-screen, textured"};
            static const char* const outside[] = {"?", "the copy its textures read", "the picture shown (cleared, copied), the vsync's rest",
                                                  "the ambient occlusion: its pyramid", "the ambient occlusion: the occlusion",
                                                  "the ambient occlusion: the blur across", "the ambient occlusion: the blur down, onto the target",
                                                  "the ambient occlusion: the upsample onto the target", "the ambient occlusion: the blur across, small",
                                                  "the ambient occlusion: the blur down, small"};
            char b[128];
            if ((k >> 63) == 0) {
                std::snprintf(b, sizeof b, "outside: block %04x %llu x %llu, %s", static_cast<unsigned>(k & 0x3fff), static_cast<unsigned long long>((k >> 24) & 0xfffff),
                              static_cast<unsigned long long>((k >> 44) & 0x3fff), outside[std::min<std::uint64_t>((k >> 58) & 15, 9)]);
                return std::string(b);
            }
            std::snprintf(b, sizeof b, "block %04x psm %02x %llu x %llu, %s: %s", static_cast<unsigned>(k & 0x3fff), static_cast<unsigned>((k >> 14) & 0x3f),
                          static_cast<unsigned long long>((k >> 24) & 0xfffff), static_cast<unsigned long long>((k >> 44) & 0x3fff),
                          (k >> 20 & 1) != 0 ? "the MRP's" : "the replica's", kinds[(k >> 58) & 15]);
            return std::string(b);
        },
        [](std::uint64_t k) { return (k >> 63) == 0 ? 0 : ((k >> 24) & 0xfffff) * ((k >> 44) & 0x3fff); });

    // (testing, RAC2_MRP_TIE_STATS=1) the world's ties and shrubs drawn by tie.vert, every 600 vsyncs: batch primitives, their instances,
    // one-instance primitives, draws
    static const bool tie_stats = std::getenv(RAC_ENV("MRP_TIE_STATS")) != nullptr;
    if (tie_stats && vsyncs_ % 600 == 0) {
        std::fprintf(stderr, "[%s] vsync %llu, the world's ties and shrubs over 600 vsyncs: %llu batch primitives (%llu instances), %llu of one instance; "
                     "%llu draws in all\n", tag_, (unsigned long long)vsyncs_, (unsigned long long)st_tie_batches_, (unsigned long long)st_tie_batched_,
                     (unsigned long long)st_tie_single_, (unsigned long long)st_tie_draws_);
        st_tie_batches_ = st_tie_batched_ = st_tie_single_ = st_tie_draws_ = 0;
    }
    free_old_pictures();
    // textures unused for a while (and done on the GPU) freed
    reclaim_textures(vsyncs_ % 120 == 0);
    if (vsyncs_ % 120 == 0) pool_trim();
    if (vsyncs_ % 60 == 0) {  // (published for the debug tools; printed with RAC2_GPU_STATS)
        GsStats& g = g_gs_stats;
        g.prims = st_prims_, g.draws = st_draws_, g.tex_up = st_tex_up_, g.copies = st_copies_, g.fetches = st_fetches_;
        g.downloads = st_downloads_, g.textures = texs_.size(), g.targets = rts_.size(), g.fence_us = st_fence_us_, g.lock_us = st_lock_us_;
        g.vsync = vsyncs_;
    }
    if (!stats_ && vsyncs_ % 60 == 0) {
        st_fence_us_ = st_lock_us_ = 0;
        st_prims_ = st_draws_ = st_tex_up_ = st_copies_ = st_fetches_ = st_t8_ = st_downloads_ = st_rows_up_ = 0;
    }
    if (stats_ && vsyncs_ % 60 == 0) {
        std::fprintf(stderr, "[%s] waits over 60 vsyncs: fence %.1f ms, queue lock %.1f ms\n", tag_, st_fence_us_ / 1000.0, st_lock_us_ / 1000.0);
        if (st_ghosts_ + st_ghost_takes_ + st_ghost_settles_ != 0 || !ghosts_.empty())
            std::fprintf(stderr, "[%s] ghosts over 60 vsyncs: %llu kept aside, %llu taken by the next target, %llu read back into the memory; %zu held\n", tag_,
                         static_cast<unsigned long long>(st_ghosts_), static_cast<unsigned long long>(st_ghost_takes_),
                         static_cast<unsigned long long>(st_ghost_settles_), ghosts_.size());
        st_ghosts_ = st_ghost_takes_ = st_ghost_settles_ = 0;
        std::uint64_t held = 0, pooled = 0, staged = 0;
        for (const auto& [k, t] : texs_) held += t.img != nullptr ? std::uint64_t{t.img->w} * t.img->h * 4 : 0;
        for (const auto& [k, v] : tex_pool_)
            for (const Pooled& p : v) pooled += std::uint64_t{p.img->w} * p.img->h * 4;
        for (const Slot& s : slots_) {
            for (const GsBuffer* b : s.stage) staged += b->size;
            for (const GsBuffer* b : s.verts) staged += b->size;
        }
        std::fprintf(stderr, "[%s] memory: textures %zu (%llu KB), pooled %zu (%llu KB), pictures %zu + %zu old, slots' buffers %llu KB\n", tag_, texs_.size(),
                     static_cast<unsigned long long>(held >> 10), tex_pooled_, static_cast<unsigned long long>(pooled >> 10), present_.size(), old_pictures_.size(),
                     static_cast<unsigned long long>(staged >> 10));
        st_fence_us_ = st_lock_us_ = 0;
        std::fprintf(stderr, "[%s] vsync %llu: %llu prims, %llu draws, %llu texture uploads, %llu copies, %llu in-place reads, %llu T8-in-frame, %llu downloads, %llu rows up; %zu textures, %zu targets\n", tag_,
                     static_cast<unsigned long long>(vsyncs_), static_cast<unsigned long long>(st_prims_), static_cast<unsigned long long>(st_draws_),
                     static_cast<unsigned long long>(st_tex_up_), static_cast<unsigned long long>(st_copies_),
                     static_cast<unsigned long long>(st_fetches_), static_cast<unsigned long long>(st_t8_), static_cast<unsigned long long>(st_downloads_), static_cast<unsigned long long>(st_rows_up_), texs_.size(), rts_.size());
        std::fprintf(stderr, "[%s]   batch breaks: room %llu pipe %llu set %llu tex %llu region %llu flags %llu other-push %llu scissor %llu depth/blend-const %llu; overlaps (AFAIL, reads) %llu, AFAIL one half %llu\n", tag_,
                     (unsigned long long)st_break_[0], (unsigned long long)st_break_[1], (unsigned long long)st_break_[2], (unsigned long long)st_break_[3],
                     (unsigned long long)st_break_[4], (unsigned long long)st_break_[5], (unsigned long long)st_break_[6], (unsigned long long)st_break_[7],
                     (unsigned long long)st_break_[8], (unsigned long long)st_two_breaks_, (unsigned long long)st_two_one_);
        std::fprintf(stderr, "[%s]   type 9 (ties, moby chunks): %llu by tie.vert (%llu with the coverage), %llu triangles made here (texture from a target "
                     "%llu, no room %llu, cover %llu, no record %llu)\n", tag_, (unsigned long long)st_tie_gpu_, (unsigned long long)st_tie_cov_,
                     (unsigned long long)st_tie_cpu_,
                     (unsigned long long)st_tie_why_[0], (unsigned long long)st_tie_why_[1], (unsigned long long)st_tie_why_[2],
                     (unsigned long long)st_tie_why_[3]);
        st_tie_gpu_ = st_tie_cpu_ = st_tie_cov_ = 0;
        for (auto& w : st_tie_why_) w = 0;
        for (auto& b : st_break_) b = 0;
        st_two_breaks_ = st_two_one_ = 0;
        st_prims_ = st_draws_ = st_tex_up_ = st_copies_ = st_fetches_ = st_t8_ = st_downloads_ = st_rows_up_ = 0;
    }
}

bool GsCore::picture(GpuPicture& out) {
    std::lock_guard<std::mutex> lock(pic_m_);
    if (latest_.handle == nullptr) return false;
    out = latest_;
    return true;
}


}  // namespace

std::unique_ptr<GsRenderer> create_gs_core(std::unique_ptr<GsDevice> device, std::string& error) {
    auto gs = std::make_unique<GsCore>(std::move(device));
    if (!gs->init(error)) return nullptr;
    return gs;
}

std::unique_ptr<GsRenderer> create_gs_core(std::unique_ptr<GsDevice> device, GsDeviceExtras* extras, std::string& error) {
    auto gs = std::make_unique<GsCore>(std::move(device), extras);
    if (!gs->init(error)) return nullptr;
    return gs;
}

}  // namespace rac::gs_gpu
