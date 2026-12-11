// tests/gs/g3_live.cpp: docs/gs.md section 12, G3 step 2. Linked into a scratch rac2-boot (tests/gs/g3_live.patch, never into
// rac2 itself): rac2's own replica hands this the input the capture records (section 11) as it plays -- its gif calls, its reads,
// its vsyncs -- and the engine's replica and core, on a Vulkan device of their own, draw it alongside rac2's GS. At every vsync
// of the window the engine's core publishes its picture as rac2's does; G3E_DUMP_PICTURE=<dir> writes them (the engine's core
// reads the G3E_ prefix here), RAC2_DUMP_PICTURE=<dir> rac2's, and tests/gs/g3_pictures.py compares the two.
// Env: G3_LIVE_FROM=<vsync> (the window's first; unset: off), G3_LIVE_VSYNCS=<n> (120), G3_LIVE_SHADERS=<the facade's SPIR-V
// dir, run_g2b.sh's fsh>, G3_LIVE_GPU=<part of the device's name>, G3_LIVE_DROP=<n> (the negative control: every n-th gif call
// not given to the engine), G3_LIVE_SHOW=1 (a window: the engine's GS drawn on the window renderer's device and shown in
// place of rac2's, from its first picture on; with G3_LIVE_FROM=0 and G3_LIVE_VSYNCS large, the game played through it).
// Plain types only at the seam: this file sees none of rac2's headers.
#include "g3_engine.h"

#include <rac/gs_gpu/gs_hooks.h>

#include <atomic>
#include <cstddef>
#include <deque>
#include <mutex>
#include <cstdio>
#include <fstream>
#include <iterator>

// rac2's own (linked into its rac2-boot): what the engine's core asks its game for, answered as rac2's core is
namespace rac2::vu1 {
std::uint64_t program_hash(std::uint32_t prog);
}
namespace rac2::gs {
float hud_squeeze();
}
namespace rac2::mrp {  // (G3_LIVE_STATE=1: printed at the window's start, what rac2's core is told of the MRP)
int chain_2d_mode();
int tfrag_mode();
extern bool g_tfrag_gpu;
int moby_draw_mode();
bool world_native_on();
bool texture_assets_start();
bool texture_assets_ready();
bool world_assets_start();
}
// (the patch's, G4.3) a device of rac2's for the engine's core (its GsDevice: the module's declaration, rac2's namespace), and the
// MRP's view tangents
void* g3_live_rac2_gs_device(VkInstance i, VkPhysicalDevice p, VkDevice d, std::uint32_t fam, VkQueue q, std::mutex* lock,
                             bool local_read) __attribute__((weak));
void g3_live_rac2_view_tan(float* x, float* y) __attribute__((weak));
// (the patch's rac2 core, at its AO: the tangents it took, queued here for the engine's core's AO of the same frame -- the game's
// thread changes them at any time, so reading them later can give the next frame's)
void g3_live_tan_used(float x, float y);

// (the patch's, rac2's replica) its marks as they are now, packed as g3_marks(): moby 1, wide 2, sub << 2, fx << 8, fx_id << 32
std::uint64_t g3_live_rac2_marks() __attribute__((weak));
// (the same) its MRP sky open: the EE's triangles its state, not drawn -- the rule rac2's replica keeps in sink_prim, the game's here
bool g3_live_rac2_sky() __attribute__((weak));
std::uint64_t g3_live_record_sum(int type, const void* rec, std::uint32_t group, std::uint32_t n, std::uint32_t b0) __attribute__((weak));

namespace {

namespace A = rac::gs;

// (G3_LIVE_PROXY_VS=<v>, testing: the device behind a proxy that logs the draws of the window's vsync v -- from its previous vsync
// to its own --, one line each, to G3_LIVE_PROXY_LOG, and with G3_LIVE_PROXY_N=<n> drops those after its n-th: the first draw at
// which two devices' pictures part, by bisection on n)
std::atomic<long> g_proxy_at{-1};  // (the window's vsyncs done)
struct ProxyDevice final : rac::gs_gpu::GsDevice {
    std::unique_ptr<rac::gs_gpu::GsDevice> d;
    long vs = -1, n = -1, count = 0;
    std::FILE* log = nullptr;
    explicit ProxyDevice(std::unique_ptr<rac::gs_gpu::GsDevice> inner) : d(std::move(inner)) {
        vs = std::atol(std::getenv("G3_LIVE_PROXY_VS"));
        if (const char* e = std::getenv("G3_LIVE_PROXY_N")) n = std::atol(e);
        if (const char* e = std::getenv("G3_LIVE_PROXY_LOG")) log = std::fopen(e, "w");
    }
    bool pass(const char* what, const rac::gs_gpu::GsDrawKey& k, std::uint32_t count_v, std::uint32_t inst) {
        if (g_proxy_at.load() != vs) return true;
        const long i = count++;
        if (log != nullptr) {
            const std::uint32_t* pw = reinterpret_cast<const std::uint32_t*>(&k.push);
            std::fprintf(log, "%ld %s pipe %x pad %x tex %s cmp %u dw %u bc %a sc %d,%d %ux%u n %u i %u push", i, what, k.pipe, k.pad,
                         k.tex == nullptr ? "-" : k.tex == target_ ? "rt" : "img", k.cmp, k.dwrite, static_cast<double>(k.bconst), k.sc.x, k.sc.y,
                         k.sc.w, k.sc.h, count_v, inst);
            for (std::size_t w = 0; w < sizeof(k.push) / 4; ++w) std::fprintf(log, " %x", pw[w]);
            std::fputc('\n', log);
        }
        return n < 0 || i < n;
    }
    bool init(bool tie, bool tv, std::string& e) override { return d->init(tie, tv, e); }
    const rac::gs_gpu::GsCaps& caps() const override { return d->caps(); }
    const char* tag() const override { return d->tag(); }
    rac::gs_gpu::GsBuffer* make_buffer(rac::gs_gpu::GsBufferKind k, std::uint64_t s) override { return d->make_buffer(k, s); }
    void destroy(rac::gs_gpu::GsBuffer* b) override { d->destroy(b); }
    rac::gs_gpu::GsImage* make_image(rac::gs_gpu::GsImageKind k, std::uint32_t w, std::uint32_t h) override { return d->make_image(k, w, h); }
    void destroy(rac::gs_gpu::GsImage* im) override { d->destroy(im); }
    const void* picture(rac::gs_gpu::GsImage* p) override { return d->picture(p); }
    bool set_tie_buffers(int s, rac::gs_gpu::GsBuffer* a, rac::gs_gpu::GsBuffer* b, rac::gs_gpu::GsBuffer* c) override { return d->set_tie_buffers(s, a, b, c); }
    void use_tie(bool on) override { d->use_tie(on); }
    void wait_slot(int s) override { d->wait_slot(s); }
    void begin_slot(int s) override { d->begin_slot(s); }
    std::uint64_t submit_slot(int s) override {
        if (log != nullptr) std::fflush(log);
        return d->submit_slot(s);
    }
    void wait_idle() override { d->wait_idle(); }
    void clear_texture(rac::gs_gpu::GsImage* t) override { d->clear_texture(t); }
    void clear_depth(rac::gs_gpu::GsImage* t) override { d->clear_depth(t); }
    void upload_rows(rac::gs_gpu::GsImage* t, rac::gs_gpu::GsImage* c, const rac::gs_gpu::GsBuffer* s, std::uint64_t o, std::uint32_t w, std::uint32_t y0,
                     std::uint32_t y1, float sx, float sy) override {
        d->upload_rows(t, c, s, o, w, y0, y1, sx, sy);
    }
    void copy_regions(rac::gs_gpu::GsImage* t, rac::gs_gpu::GsImage* c, const std::vector<rac::gs_gpu::GsRect>& r) override { d->copy_regions(t, c, r); }
    void read_rows(rac::gs_gpu::GsImage* t, rac::gs_gpu::GsImage* c, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float sy,
                   rac::gs_gpu::GsBuffer* b) override {
        d->read_rows(t, c, w, y0, y1, sx, sy, b);
    }
    void upload_texture(rac::gs_gpu::GsImage* t, const rac::gs_gpu::GsBuffer* s, std::uint64_t o) override { d->upload_texture(t, s, o); }
    void begin_rendering(rac::gs_gpu::GsImage* t, rac::gs_gpu::GsImage* z) override {
        target_ = t;
        d->begin_rendering(t, z);
    }
    void end_rendering() override { d->end_rendering(); }
    bool draw(const rac::gs_gpu::GsDrawKey& k, const rac::gs_gpu::GsBuffer* vb, std::uint32_t f, std::uint32_t c, const std::uint32_t* pal) override {
        return !pass("draw", k, c, 1) || d->draw(k, vb, f, c, pal);
    }
    bool draw_indexed(const rac::gs_gpu::GsDrawKey& k, const rac::gs_gpu::GsBuffer* vb, const rac::gs_gpu::GsBuffer* ib, std::uint32_t f, std::uint32_t c,
                      const std::uint32_t* pal) override {
        return !pass("indexed", k, c, 1) || d->draw_indexed(k, vb, ib, f, c, pal);
    }
    bool draw_instanced(const rac::gs_gpu::GsDrawKey& k, const rac::gs_gpu::GsBuffer* r, const rac::gs_gpu::GsBuffer* ib, const rac::gs_gpu::GsBuffer* in,
                        std::uint32_t f, std::uint32_t c, std::int32_t vb, std::uint32_t fi, std::uint32_t ni, const std::uint32_t* pal) override {
        return !pass("instanced", k, c, ni) || d->draw_instanced(k, r, ib, in, f, c, vb, fi, ni, pal);
    }
    void present_copy(rac::gs_gpu::GsImage* t, rac::gs_gpu::GsImage* s, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) override {
        d->present_copy(t, s, x, y, w, h);
    }
    void present_upload(rac::gs_gpu::GsImage* s, const rac::gs_gpu::GsBuffer* b, std::uint64_t o) override { d->present_upload(s, b, o); }
    void read_image(rac::gs_gpu::GsImage* i, rac::gs_gpu::GsBuffer* b) override { d->read_image(i, b); }
    bool init_mrp(bool tv, std::string& e) override { return d->init_mrp(tv, e); }
    rac::gs_gpu::GsTfrag* tfrag() override { return d->tfrag(); }
    void warm_pipelines() override { d->warm_pipelines(); }
    void clear_target(rac::gs_gpu::GsImage* t) override { d->clear_target(t); }
    void copy_image(rac::gs_gpu::GsImage* s, rac::gs_gpu::GsRect r, rac::gs_gpu::GsImage* t, std::int32_t x, std::int32_t y) override { d->copy_image(s, r, t, x, y); }
    void blit_image(rac::gs_gpu::GsImage* s, rac::gs_gpu::GsRect a, rac::gs_gpu::GsImage* t, rac::gs_gpu::GsRect b, bool l) override { d->blit_image(s, a, t, b, l); }
    void sample(rac::gs_gpu::GsImage* i) override { d->sample(i); }
    bool sampled(const rac::gs_gpu::GsImage* i) const override { return d->sampled(i); }
    bool ambient_occlusion(rac::gs_gpu::GsImage* c, rac::gs_gpu::GsImage* z, const rac::gs_gpu::GsAo& a) override { return d->ambient_occlusion(c, z, a); }
    void present_begin(rac::gs_gpu::GsImage* s, bool c) override { d->present_begin(s, c); }
    void present_end(rac::gs_gpu::GsImage* s) override { d->present_end(s); }
    rac::gs_gpu::GsImage* target_ = nullptr;
};
std::unique_ptr<rac::gs_gpu::GsDevice> proxied(std::unique_ptr<rac::gs_gpu::GsDevice> d) {
    if (std::getenv("G3_LIVE_PROXY_VS") == nullptr) return d;
    return std::make_unique<ProxyDevice>(std::move(d));
}

// (G3_LIVE_MARKS=1, G4) a primitive's fingerprint: its kind, state, marks and vertices -- rac2's and the engine's compared per vsync
struct PrimSum {
    std::uint64_t h = 1469598103934665603ull;
    void add(const void* d, std::size_t n) {
        const auto* b = static_cast<const std::uint8_t*>(d);
        for (std::size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
};
std::uint64_t prim_sum(int type, std::uint64_t marks, bool clip, std::uint64_t prim, std::uint64_t frame, std::uint64_t tex0, const void* v,
                       std::size_t n, std::size_t stride, std::uint64_t rsum, const std::uint64_t* st) {
    PrimSum s;
    if (st != nullptr) s.add(st, 24 * 8);  // (the whole drawing state, g3_state's words)
    s.add(&rsum, 8), s.add(&type, sizeof type), s.add(&marks, 8), s.add(&clip, 1), s.add(&prim, 8), s.add(&frame, 8), s.add(&tex0, 8), s.add(&n, sizeof n);
    for (std::size_t i = 0; i < n; ++i) s.add(static_cast<const std::uint8_t*>(v) + i * stride, offsetof(A::Vertex, fog) + 1);
    return s.h;
}
std::string describe(int type, std::uint64_t marks, bool vu, std::uint64_t prim, std::uint64_t frame, const void* v, std::size_t n,
                     std::size_t stride, const std::uint64_t* st = nullptr) {
    char b[1024];
    int at = std::snprintf(b, sizeof b, "type %d marks %llx vu %d prim %llx frame %llx, %zu vertices", type, (unsigned long long)marks, vu ? 1 : 0,
                           (unsigned long long)prim, (unsigned long long)frame, n);
    for (std::size_t i = 0; i < n && i < 3 && at < 200; ++i) {
        const auto* w = reinterpret_cast<const A::Vertex*>(static_cast<const std::uint8_t*>(v) + i * stride);
        at += std::snprintf(b + at, sizeof b - at, " (%.0f,%.0f z %x)", w->x, w->y, w->z);
    }
    if (st != nullptr)  // (the drawing state's words, g3_state's: those not 0, by index)
        for (int i = 0; i < 24 && at < 1000; ++i)
            if (st[i] != 0) at += std::snprintf(b + at, sizeof b - at, " %d:%llx", i, (unsigned long long)st[i]);
    return b;
}
struct PrimLog {
    std::vector<std::uint64_t> sums;
    std::vector<std::uint64_t> marks;
    std::vector<int> types;
    std::vector<std::string> info;  // (G3_LIVE_MARKS=2: each primitive described, for the first differences)
    long other = 0;  // (rac2's: its own kinds 7 and 8 -- a frame's picture, the host's 3D -- not given to the engine)
    void clear() { sums.clear(), marks.clear(), types.clear(), info.clear(), other = 0; }
};

// The engine core's hooks, from rac2: its VU1 programs' hashes (the moby and tfrag programs' primitives), its HUD's squeeze.
// rac2's primitive marks (the effects', the substituted chains') stay unknown: its replica's, not the engine's (G4).
struct Rac2Hooks : rac::gs_gpu::Hooks {
    std::uint64_t program_hash(std::uint32_t page) override { return rac2::vu1::program_hash(page); }
    float hud_squeeze() override { return rac2::gs::hud_squeeze(); }
    rac::gs_gpu::PrimMarks marks(const A::Primitive& p) override {  // (the packing g3_live_rac2_marks gives the replica's kick)
        rac::gs_gpu::PrimMarks m;
        m.moby = (p.marks & 1) != 0, m.wide = (p.marks & 2) != 0, m.sub = static_cast<std::uint8_t>((p.marks >> 2) & 3);
        m.fx = static_cast<std::uint8_t>(p.marks >> 8), m.fx_id = static_cast<std::uint32_t>(p.marks >> 32);
        return m;
    }
    // (the MRP: rac2's own answers; the engine's core asks only with G3E_RENDERER=mrp on a device that draws it)
    int chain_2d_mode() override { return rac2::mrp::chain_2d_mode(); }
    int moby_draw_mode() override { return rac2::mrp::moby_draw_mode(); }
    bool texture_assets_start() override { return rac2::mrp::texture_assets_start(); }
    bool texture_assets_ready() override { return rac2::mrp::texture_assets_ready(); }
    bool world_native_on() override { return rac2::mrp::world_native_on(); }
    bool world_assets_start() override { return rac2::mrp::world_assets_start(); }
#if RAC_GS_GPU_MRP
    // (the MRP's records read by rac2's code: docs/gs-g6.md 0c)
    void tie_triangles(const rac::gs_gpu::mrp::TieDraw& d, std::uint32_t group, std::uint64_t xyoffset, bool flat,
                       std::vector<rac::gs::Vertex>& out) override {
        rac::gs_gpu::mrp::tie_triangles_rac2(d, group, xyoffset, flat, out);
    }
    bool tfrag_triangles(const rac::gs_gpu::mrp::TfragDraw& d, std::uint32_t group, std::uint64_t xyoff, bool flat, std::vector<rac::gs::Vertex>& out,
                         std::vector<std::uint8_t>* adc) override {
        return rac::gs_gpu::mrp::tfrag_triangles_rac2(d, group, xyoff, flat, out, adc);
    }
    const std::vector<std::uint32_t>& tie_col(const rac::gs_gpu::mrp::TieDraw& d) override { return rac2::mrp::tie_col(d); }
    void moby_native_cpu(const rac::gs_gpu::mrp::TieDraw& d, std::vector<std::uint32_t>& mv, std::vector<std::uint32_t>& col) override {
        rac2::mrp::moby_native_cpu(d, mv, col);
    }
    const rac::gs_gpu::mrp::Texture* texture_asset(std::uint64_t hash, int& mip, std::uint64_t& id) override {
        return rac2::mrp::texture_asset(hash, mip, id);
    }
    const rac::gs_gpu::mrp::Texture* world_group_texture(const rac::gs_gpu::mrp::TieTemplate& t, std::uint32_t group, std::uint64_t& id) override {
        return rac2::mrp::world_group_texture(t, group, id);
    }
#endif
    float view_tan_x() override { return view_tan(0); }
    float view_tan_y() override { return view_tan(1); }
    static float view_tan(int i);
};
// the tangents rac2's core's AO took, frame by frame (G3_LIVE_TAN_NOW=1: read when the engine's core asks, as before)
std::mutex g_tan_m;
std::deque<std::pair<float, float>> g_tan_q;
long g_tan_taken = 0, g_tan_now = 0;
float Rac2Hooks::view_tan(int i) {
    static thread_local float y = 0;
    if (i == 1) return y;
    static const bool now = std::getenv("G3_LIVE_TAN_NOW") != nullptr;
    float t[2] = {0, 0};
    {
        std::lock_guard<std::mutex> l(g_tan_m);
        if (!now && !g_tan_q.empty()) {
            t[0] = g_tan_q.front().first, t[1] = g_tan_q.front().second, g_tan_q.pop_front(), ++g_tan_taken;
        } else {
            if (g3_live_rac2_view_tan != nullptr) g3_live_rac2_view_tan(&t[0], &t[1]);
            const long n = ++g_tan_now;
            if ((n & (n - 1)) == 0)
                std::fprintf(stderr, "[g3-live] the AO's tangents read now (%ld times; %ld from rac2's AO)\n", g_tan_now, g_tan_taken);
        }
    }
    y = t[1];
    return t[0];
}
constexpr std::size_t kVram = 4u << 20;

struct Live {
    long from = -1, vsyncs = 120, drop = 0;
    bool marks = false, no_core = false;
    bool detail = false;  // (G3_LIVE_MARKS=2)
    bool vu_only = false;  // (G3_LIVE_VU_ONLY=1: VU1's primitives only -- the MRP's 2D is rac2's own GIF reader's, chain_2d, G4.2)
    // (G3_LIVE_MARKS, G3_LIVE_NO_CORE: the replicas' primitives compared, no engine core)
    bool no_emit = false;
    bool no_regs = false;  // (G3_LIVE_NO_REGS=1: rac2's writes outside its GIF data not given)  // (G3_LIVE_NO_EMIT=1: rac2's own primitives not given -- the negative control of step 2)
    long emitted = 0;
    long drop_record = 0, records = 0;  // (G3_LIVE_DROP_RECORD=n: every n-th record primitive not given)
    // (G3_LIVE_MRP=1, G4.3: the engine's core built with RAC_GS_GPU_MRP=1, g3_live.sh's G3_MRP_RAC2, on a device of rac2's own)
    bool mrp = false;
    PrimLog log_a, log_b;                 // (a: rac2's, b: the engine's; this vsync's)
    long m_same = 0, m_diff = 0, m_other = 0, m_prims = 0, m_marked = 0;
    long vs = 0, done = 0, gifs = 0, reads = 0, read_diff = 0, dropped = 0;
    bool on = false, over = false, adopted = false;
    std::mutex pic_mu;  // (picture(): the window's thread)
    std::unique_ptr<rac::gs_gpu::GsRenderer> core;
    std::unique_ptr<g3e::EngineSide> eng;
    std::vector<std::uint8_t> rb;

    Live() {
        if (const char* f = std::getenv("G3_LIVE_FROM")) from = std::atol(f);
        if (const char* n = std::getenv("G3_LIVE_VSYNCS")) vsyncs = std::atol(n);
        if (const char* d = std::getenv("G3_LIVE_DROP")) drop = std::atol(d);
        marks = std::getenv("G3_LIVE_MARKS") != nullptr;
        detail = marks && std::atoi(std::getenv("G3_LIVE_MARKS")) >= 2;
        vu_only = std::getenv("G3_LIVE_VU_ONLY") != nullptr;
        no_emit = std::getenv("G3_LIVE_NO_EMIT") != nullptr;
        no_regs = std::getenv("G3_LIVE_NO_REGS") != nullptr;
        if (const char* e = std::getenv("G3_LIVE_DROP_RECORD")) drop_record = std::atol(e);
        no_core = std::getenv("G3_LIVE_NO_CORE") != nullptr;
        mrp = std::getenv("G3_LIVE_MRP") != nullptr;
    }
    bool start(const std::uint8_t* vram, const std::uint64_t* regs) {
        const char* dir = std::getenv("G3_LIVE_SHADERS");
        if (dir == nullptr) return fail("G3_LIVE_SHADERS unset");
        for (const char* f : {"gs.vert", "gs.frag", "gs_early.frag", "gs_fetch.frag", "gs_dst.frag"}) {
            std::ifstream in(std::string(dir) + "/" + f + ".spv", std::ios::binary);
            g3e::g_spv.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (g3e::g_spv.back().empty()) return fail(std::string("no ") + f + ".spv");
        }
        // (G4.4, those there: the facade's MRP frame -- both, or neither --, its ties, its tfrags; g3_engine.h's facade_shaders order)
        for (const char* f : {"mrp_gs.vert", "mrp_gsz.vert", "tie.vert", "mrp_tie.vert", "mrp_tie_inst.vert", "mrp_tfrag.comp", "gs_simple.frag",
                              "gs_simple_early.frag", "mrp_ao.vert", "mrp_mxao_pyr.frag", "mrp_mxao.frag", "mrp_ao_blur.frag"}) {
            std::ifstream in(std::string(dir) + "/" + f + ".spv", std::ios::binary);
            g3e::g_spv.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        if (g3e::g_spv[5].empty() != g3e::g_spv[6].empty()) return fail("mrp_gs.vert and mrp_gsz.vert: both, or neither");
        static Rac2Hooks hooks;
        if (std::getenv("G3_LIVE_NO_HOOKS") == nullptr) rac::gs_gpu::set_hooks(&hooks);
        std::string error;
        if (!no_core) {
            if (!adopted && !g3e::g_dev.init(std::getenv("G3_LIVE_GPU"), error)) return fail(error);
            if (mrp) {  // (G4.3)
#if !RAC_GS_GPU_MRP
                return fail("G3_LIVE_MRP: the engine's core built without the MRP (g3_live.sh's G3_MRP_RAC2)");
#else
                if (g3_live_rac2_gs_device == nullptr) return fail("G3_LIVE_MRP: no rac2 device (the patch)");
                g3e::Device& d = g3e::g_dev;
                void* dev = g3_live_rac2_gs_device(d.instance, d.physical, d.device, d.family, d.queue, d.qm, d.local_read);
                // (rac2's GsDevice, the same declaration as the module's in its namespace: g3_live.sh compares them)
                core = rac::gs_gpu::create_gs_core(proxied(std::unique_ptr<rac::gs_gpu::GsDevice>(static_cast<rac::gs_gpu::GsDevice*>(dev))), error);
#endif
            } else {
                core = g3e::make_engine(error, proxied);
            }
            if (!core) return fail(error);
        }
        eng = std::make_unique<g3e::EngineSide>();
        {
            std::lock_guard<std::mutex> tl(g_tan_m);
            g_tan_q.clear();  // (rac2's AO's tangents from here on)
        }
        eng->core = core.get();
        // (G4) rac2's marks given to the engine's replica at each kick: what rac2's replica has at that point of the same data
        if (g3_live_rac2_marks != nullptr && std::getenv("G3_LIVE_NO_MARKS") == nullptr)
            eng->on_kick = [](A::Gs&, A::Primitive& p) {
                p.marks = g3_live_rac2_marks();
                return !(g3_live_rac2_sky != nullptr && g3_live_rac2_sky() && !p.vu && (p.type == 3 || p.type == 4));
            };
        if (marks)
            eng->on_prim = [this](const A::Primitive& p) {
                if (vu_only && !p.vu) return;
                const std::uint64_t rsum = (p.type == 9 || p.type == 10) && g3_live_record_sum != nullptr
                                               ? g3_live_record_sum(p.type, p.record.get(), p.group, p.n, p.b0) : 0;
                std::uint64_t w[24] = {};
                static_assert(sizeof(A::DrawState) == 17 * 8);
                std::memcpy(w, &p.st, 17 * 8);
                w[17] = p.vu_start, w[18] = static_cast<std::uint64_t>(p.mip_lo), w[19] = static_cast<std::uint64_t>(p.mip_n);
                for (int i = 0; i < 3; ++i) w[20 + i] = p.mip_tex0[i];
                log_b.sums.push_back(prim_sum(p.type, p.marks, p.clip, p.st.prim, p.st.frame, p.tex ? p.st.tex0 : 0, p.v.data(), p.v.size(),
                                              sizeof(A::Vertex), rsum, w));
                log_b.marks.push_back(p.marks), log_b.types.push_back(p.type);
                if (detail) log_b.info.push_back(describe(p.type, p.marks, p.vu, p.st.prim, p.st.frame, p.v.data(), p.v.size(), sizeof(A::Vertex), w));
            };
        // (as rac2's rc_gpu.cpp sets its replica with a GPU backend: consecutive triangles of one state as one primitive; G3_LIVE_RUNS=0 not)
        const char* runs = std::getenv("G3_LIVE_RUNS");
        eng->gs.set_batch_runs(runs == nullptr || std::strcmp(runs, "0") != 0);
        std::memcpy(eng->gs.vram(), vram, kVram);
        eng->gs.regs_set(regs);
        if (std::getenv("G3_LIVE_STATE") != nullptr)
            std::fprintf(stderr, "[g3-live] rac2's MRP state: chain_2d %d tfrag %d (gpu %d) moby_draw %d world_native %d texture_assets %d world_assets %d\n",
                         rac2::mrp::chain_2d_mode(), rac2::mrp::tfrag_mode(), rac2::mrp::g_tfrag_gpu ? 1 : 0, rac2::mrp::moby_draw_mode(),
                         rac2::mrp::world_native_on() ? 1 : 0, rac2::mrp::texture_assets_start() ? 1 : 0, rac2::mrp::world_assets_start() ? 1 : 0);
        std::fprintf(stderr, "[g3-live] the engine's GS on %s (local read %d), from vsync %ld for %ld%s%s\n",
                     no_core ? "(none: G3_LIVE_NO_CORE)" : g3e::g_dev.name.c_str(), g3e::g_dev.local_read, from, vsyncs,
                     marks ? ", the primitives compared" : "", eng->on_kick ? ", rac2's marks" : "");
        return true;
    }
    bool fail(const std::string& why) {
        std::fprintf(stderr, "[g3-live] off: %s\n", why.c_str());
        over = true;
        return false;
    }
    // (G3_LIVE_MARKS, at each vsync) this vsync's primitives of both replicas, in order
    void compare() {
        m_other += log_a.other;
        m_prims += static_cast<long>(log_a.sums.size());
        for (std::uint64_t m : log_a.marks) m_marked += m != 0;
        if (log_a.sums == log_b.sums) {
            ++m_same;
        } else if (m_diff++ < 8) {
            std::size_t i = 0;
            while (i < log_a.sums.size() && i < log_b.sums.size() && log_a.sums[i] == log_b.sums[i]) ++i;
            std::fprintf(stderr, "[g3-live] vsync %ld: primitives differ at %zu of %zu / %zu (rac2 / engine)", vs, i, log_a.sums.size(),
                         log_b.sums.size());
            if (i < log_a.sums.size()) std::fprintf(stderr, "; rac2's type %d marks %llx", log_a.types[i], (unsigned long long)log_a.marks[i]);
            if (i < log_b.sums.size()) std::fprintf(stderr, "; the engine's type %d marks %llx", log_b.types[i], (unsigned long long)log_b.marks[i]);
            std::fprintf(stderr, "\n");
            if (!log_a.info.empty() && !log_b.info.empty())
                for (std::size_t j = i; j < i + 4; ++j)
                    std::fprintf(stderr, "[g3-live]   %zu: rac2 %s\n[g3-live]   %zu: engine %s\n", j, j < log_a.info.size() ? log_a.info[j].c_str() : "-", j,
                                 j < log_b.info.size() ? log_b.info[j].c_str() : "-");
            if (!log_a.info.empty())  // (where the two meet again: what one side has in between)
                for (std::size_t k = 1; k < 64; ++k) {
                    const bool a_more = i + k < log_a.sums.size() && i < log_b.sums.size() && log_a.sums[i + k] == log_b.sums[i];
                    const bool b_more = i + k < log_b.sums.size() && i < log_a.sums.size() && log_b.sums[i + k] == log_a.sums[i];
                    if (!a_more && !b_more) continue;
                    const PrimLog& m = a_more ? log_a : log_b;
                    std::fprintf(stderr, "[g3-live]   %zu more of %s's there:\n", k, a_more ? "rac2" : "the engine");
                    for (std::size_t j = i; j < i + k && j < i + 8; ++j) std::fprintf(stderr, "[g3-live]     %s\n", m.info[j].c_str());
                    break;
                }
        }
        log_a.clear(), log_b.clear();
    }
    void finish() {
        std::lock_guard<std::mutex> lock(pic_mu);
        std::fprintf(stderr, "[g3-live] done: %ld vsyncs, %ld gif calls (%ld not given: G3_LIVE_DROP), %ld reads, %ld differ\n", done, gifs,
                     dropped, reads, read_diff);
        if (marks)
            std::fprintf(stderr, "[g3-live] primitives: %ld vsyncs the same, %ld differ; %ld primitives (%ld marked), %ld of rac2's own given, its kinds 7 and 8 not given: %ld\n",
                         m_same, m_diff, m_prims, m_marked, emitted, m_other);
        core.reset();
        eng.reset();
        g3e::g_dev.destroy();  // (its own device, not at static exit: the validation layer; an adopted one is left)
        on = false, over = true;
    }
};
Live& live() {
    static Live l;
    return l;
}

}  // namespace

// (rac2's Gs::gif, gs_global() only) a gif call as the capture's 'G' record has it
void g3_live_gif(const std::uint8_t* p, std::uint32_t qwc, int vu, std::uint32_t start, int path) {
    Live& l = live();
    if (!l.on) return;
    ++l.gifs;
    if (l.drop > 0 && l.gifs % l.drop == 0) {
        ++l.dropped;
        return;
    }
    if (!vu && path == 1) start = A::Gs::kGifPath2;  // (as the replay: VIF1's DIRECT, its VU start left as it was)
    l.eng->gs.gif_kicked(p, qwc, vu != 0, start);
}

// (rac2's Gs::read_image, gs_global() only, after it) its `n` quadwords read, the engine's replica's compared
void g3_live_read(const std::uint8_t* got, std::uint32_t qwc, std::uint32_t n) {
    Live& l = live();
    if (!l.on) return;
    l.rb.assign(qwc * 16ull, 0);
    const std::uint32_t m = l.eng->gs.read_image(l.rb.data(), qwc);
    ++l.reads;
    l.read_diff += m != n || std::memcmp(l.rb.data(), got, 16ull * n) != 0;
}

// (rac2's vsync, before its own squeeze_frame) the PCRTC's 7 registers; the memory and registers to start from
void g3_live_vsync(const std::uint8_t* vram, const std::uint64_t* regs, const std::uint64_t* crtc7) {
    Live& l = live();
    if (l.over || l.from < 0) return;
    if (l.on) {
        A::Pcrtc c;
        c.pmode = crtc7[0], c.smode2 = crtc7[1], c.dispfb1 = crtc7[2], c.display1 = crtc7[3], c.dispfb2 = crtc7[4], c.display2 = crtc7[5];
        c.bgcolor = crtc7[6];
        if (l.core) {
            std::lock_guard<std::mutex> lock(l.pic_mu);
            l.core->vsync(l.eng->gs, c);
        }
        g_proxy_at = l.done + 1;
        if (l.marks) l.compare();
        if (++l.done >= l.vsyncs) l.finish();
    }
    ++l.vs;
    if (!l.on && !l.over && l.vs >= l.from && l.start(vram, regs)) l.on = true, g_proxy_at = 0;
}

// (G3_LIVE_SHOW=1, rac2's create_vulkan_gs) the engine's GS on the window renderer's device, its picture shown in rac2's place
bool g3_live_context(VkInstance i, VkPhysicalDevice p, VkDevice d, std::uint32_t fam, VkQueue q, std::mutex* lock, bool local_read) {
    Live& l = live();
    if (l.from < 0) return false;
    g3e::g_dev.adopt(i, p, d, fam, q, lock, local_read);
    l.adopted = true;
    return true;
}
bool g3_live_picture(const void** handle, int* w, int* h, float* v1) {
    Live& l = live();
    std::lock_guard<std::mutex> lock(l.pic_mu);
    if (!l.on || !l.core) return false;
    rac::gs_gpu::GpuPicture pic;
    if (!l.core->picture(pic)) return false;
    *handle = pic.handle, *w = pic.w, *h = pic.h, *v1 = pic.v1;
    return true;
}
// (rac2's G3Show going away, before the window renderer's device does) the engine's GS released
void g3_live_stop() {
    Live& l = live();
    if (l.on) l.finish();
    l.over = true;
}

// (rac2's primitive sink, gs_global() only: G3_LIVE_MARKS) one of rac2's replica's primitives
void g3_live_prim(int type, std::uint64_t marks, bool clip, std::uint64_t prim, std::uint64_t frame, std::uint64_t tex0, const void* v,
                  std::size_t n, std::size_t stride, int flags, std::uint64_t rsum, const std::uint64_t* st) {
    const bool vu = (flags & 1) != 0;  // (flags 2: drawn by a record of rac2's GS stage, not from GIF data)
    Live& l = live();
    if (!l.on || !l.marks) return;
    if (l.vu_only && !vu) return;
    (void)flags;  // (2: one rac2 made itself -- given to the engine too, g3_live_emit)
    if (type >= 7 && type != 9 && type != 10) {  // (9, 10: a tie's or moby's group, a tfrag's -- given, g3_live_emit; 7, 8 not)
        ++l.log_a.other;
        return;
    }
    l.log_a.sums.push_back(prim_sum(type, marks, clip, prim, frame, tex0, v, n, stride, rsum, st));
    l.log_a.marks.push_back(marks), l.log_a.types.push_back(type);
    if (l.detail) l.log_a.info.push_back(describe(type, marks, vu, prim, frame, v, n, stride, st));
}

// (G4 step 2, the patch's: rac2's replica's emit_2d with a record's primitive, and its sky's end) a primitive rac2 made itself, given
// to the engine's replica where rac2's takes it (Gs::emit): its state, vertices and marks as rac2 made them, its textures the
// engine's own decodes of the same memory
struct G3Prim {
    int type;
    const std::uint64_t* st;
    const void* v;
    std::size_t n, stride;
    int vu;
    std::uint32_t vu_start;
    std::uint64_t marks;
    int clip, tex, tex_frame, mip_lo, mip_n;
    const std::uint64_t* mip_tex0;
    int runs;
    const void* record;  // (9, 10: rac2's TieDraw, TfragDraw -- held by rac2 until its primitive is drawn; here not kept past the sink)
    std::uint32_t group, rn, b0;
    const std::shared_ptr<const void>* hold;  // (10: the record's owner)
};
// (the patch's, G4.3) a register rac2's replica writes outside its GIF data -- a record's A+D writes and PRIM, a hand-off's --: the
// engine's replica writes it too (else the state a later GIF primitive leaves unset, CLAMP after a tfrag group, is another)
void g3_live_reg(std::uint32_t reg, std::uint64_t v) {
    Live& l = live();
    if (!l.on || l.no_emit || l.no_regs) return;
    l.eng->gs.write_reg(reg, v);
}
void g3_live_emit(const G3Prim& g) {
    Live& l = live();
    if (!l.on || l.no_emit) return;
    if (g.record != nullptr && l.drop_record > 0 && ++l.records % l.drop_record == 0) return;  // (the negative control of step 2b)
    static_assert(sizeof(A::DrawState) == 17 * 8);
    A::Primitive p;
    p.type = g.type;
    std::memcpy(&p.st, g.st, sizeof p.st);
    p.v.resize(g.n);
    for (std::size_t i = 0; i < g.n; ++i) std::memcpy(&p.v[i], static_cast<const std::uint8_t*>(g.v) + i * g.stride, sizeof(A::Vertex));
    p.vu = g.vu != 0, p.vu_start = g.vu_start, p.marks = g.marks, p.clip = g.clip != 0;
    p.mip_lo = g.mip_lo, p.mip_n = g.mip_n;
    if (g.record != nullptr) {  // (a tfrag's owned as rac2's primitive owns it; a tie's held by rac2 until its own core has drawn it)
        p.record = g.hold != nullptr && *g.hold != nullptr ? *g.hold : std::shared_ptr<const void>(std::shared_ptr<const void>(), g.record);
        p.group = g.group, p.n = g.rn, p.b0 = g.b0;
    }
    A::Gs& gs = l.eng->gs;
    if (g.tex_frame) p.tex_frame = true;
    else if (g.tex) p.tex = gs.texture_at_kick(p.st.tex0, p.st.texa);
    for (int i = 0; i < p.mip_n && i < 3; ++i) p.mip_tex0[i] = g.mip_tex0[i], p.mip_tex[i] = gs.texture_at_kick(g.mip_tex0[i], p.st.texa);
    ++l.emitted;
    gs.emit(p, g.runs != 0);
}
void g3_live_tan_used(float x, float y) {
    std::lock_guard<std::mutex> l(g_tan_m);
    if (g_tan_q.size() < 64) g_tan_q.emplace_back(x, y);
}
