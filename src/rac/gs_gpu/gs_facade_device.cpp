// The GS core's device (gs_device.h) on rac::gpu::Device, call by call: the core's pure GS (no MRP, no ties, no tfrags) on any
// device the facade has (docs/gs.md sections 9 and 10).
//
// One source for two cores: the engine's (rac::gs_gpu, the default) and, in tests/gs's G2b, rac2's own (gs_device.h is the same
// at 9883cd7): RAC_GS_GPU_DEVICE_NS names the namespace whose GsDevice this implements (its make_device then in <it>::facade),
// defined, with that GsDevice declared, by the file that includes this one (tests/gs/rac2_facade_device.cpp).
//
// The mapping:
//   images     Target, Copy: Target; Depth: Depth; Texture: a one-layer Texture; Present: Picture (the MRP's kinds: none)
//   buffers    the same kinds
//   slots      the same calls
//   draw       GsDrawKey.pipe's blend fields and its shader bits -> PipeKey (blend, blend_op, src, dst; alpha one / zero, add, as
//              rac2's pipelines; write_mask; vs / fs by kGsPipeFetch / kGsPipeDst / kGsPipeEarlyZ); cmp + 1 -> depth_test (rac2's
//              test is always on, its compare dynamic), dwrite; pad & 1 -> reads_target; push -> Bindings::push (GsPush, 96
//              bytes); the CLUT -> inline_data; tex -> frame (sampled linear and clamped, as rac2's one sampler), none when the
//              texture is the target itself (gs_fetch.frag reads its pixel); bconst -> blend_const; the scissor -> set_scissor
//   upload_texture   rac2 records it into a command buffer run before the slot's (a texture uploaded while a rendering is open);
//              the facade records in order: the rendering is ended, the texture uploaded and sampled, the rendering begun again
//              (loaded). The core never re-uploads a texture a draw of the same slot used before, so the order is the same picture.
//   upload_rows / read_rows   upload_rect / read_rect, through the copy and blit_image (nearest) at another scale
//   copy_regions, present_copy, present_upload, clear_texture, clear_depth, read_image   copy_regions, clear_image, upload_rect, sample
//   (G4.4, the MRP's frame: init_mrp with mrp_gs.vert and mrp_gsz.vert among the shaders) MrpTarget: Target; MrpDepth: Depth;
//              kGsPipeMrp / kGsPipeMrpZ -> those vertex shaders; clear_target, copy_image, blit_image, present_begin / end ->
//              clear_image, copy_regions, blit_image, sample; sampled(): the image's last use a sample() (rac2's layout
//              SHADER_READ_ONLY); kGsPipeSimple -> gs_simple.frag, with kGsPipeEarlyZ gs_simple_early.frag (both among the
//              shaders: caps().simple). The ambient occlusion (G4.4d) and present_view: below
//   (G4.4b, the ties' vertices on the GPU: tie.vert, mrp_tie.vert, mrp_tie_inst.vert among the shaders) kGsPipeTie -> those
//              (by kGsPipeMrp, kGsPipeInst), vertex layouts 2 (a ref, two words) and 3 (instanced: a word a vertex, a word an
//              instance); set_tie_buffers' templates and instances -> storage buffers 0 and 1 of the slot's tie draws; use_tie as
//              rac2's (the buffers bound only while on). The check (RAC2_MRP_TIE_VERIFY): not here
//   (G4.4c, the tfrags' vertices on the GPU: the module built with the MRP, mrp_tfrag.comp among the shaders, a device with
//              Caps::prologue; MRP_TFRAG_GPU=0 not) tfrag(): rac2's VkTfrag on the facade -- each slot's records (host memory) and
//              triangles' vertices (a vertex buffer the shader writes), the records' dispatch and its barrier in the slot's
//              prologue (rac2's upload command buffer, run before the slot's drawing). Its check (MRP_TFRAG_GPU_VERIFY): not here
#include <rac/facade/gpu_device.h>

#ifndef RAC_GS_GPU_DEVICE_NS
#define RAC_GS_GPU_DEVICE_NS rac::gs_gpu
#include <rac/gs_gpu/gs_facade_device.h>
#else
namespace RAC_GS_GPU_DEVICE_NS::facade {
enum : rac::gpu::ShaderId {  // (gs_facade_device.h's)
    kVert = 1, kFrag = 2, kEarly = 3, kFetch = 4, kDst = 5, kMrpGs = 6, kMrpGsz = 7, kTie = 8, kMrpTie = 9, kMrpTieInst = 10, kTfragComp = 11,
    kSimple = 12, kSimpleEarly = 13, kMrpAo = 14, kMrpMxaoPyr = 15, kMrpMxao = 16, kMrpAoBlur = 17
};
}
#endif

#include <rac/core/env.h>
#if RAC_GS_GPU_MRP
#include <rac/gs_gpu/gs_hooks.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace RAC_GS_GPU_DEVICE_NS::facade {  // (rac::gs_gpu::facade; the test's rac2::render::facade)

namespace R = RAC_GS_GPU_DEVICE_NS;
namespace G = rac::gpu;

namespace {

struct ABuf final : R::GsBuffer {
    G::Buffer* b = nullptr;
};
struct AImg final : R::GsImage {
    G::Image* im = nullptr;
    bool sampled = false;  // (its last use sample(): rac2's SHADER_READ_ONLY layout, GsDevice::sampled)
};
G::Buffer* fb(const R::GsBuffer* b) { return b != nullptr ? static_cast<const ABuf*>(b)->b : nullptr; }
G::Image* fi(R::GsImage* i) { return i != nullptr ? static_cast<AImg*>(i)->im : nullptr; }
void used(R::GsImage* i, bool sampled) {  // (an image's use: sampled, or another -- drawn into, copied, cleared)
    if (i != nullptr) static_cast<AImg*>(i)->sampled = sampled;
}

#if RAC_GS_GPU_MRP
// The MRP's tfrags on the GPU: rac2's VkTfrag (src/render/vk/vk_tfrag.cpp) on rac::gpu::Device, its records and output the same
class FacadeTfrag final : public R::GsTfrag {
public:
    static constexpr std::uint32_t kRecQw = 2 + R::mrp::kTfragImageQw + R::mrp::kTfragConstQw;  // (mrp_tfrag.comp's record)
    static constexpr std::uint32_t kMaxRecords = 2048;                                         // a slot's records
    static constexpr std::uint64_t kOutBytes = 32ull << 20;                                    // a slot's triangles' vertices
    static constexpr std::uint32_t kVertexBytes = 32;                                          // (GsVertex)

    explicit FacadeTfrag(G::Device& d) : d_(d) {}
    ~FacadeTfrag() override {
        for (Slot& s : slots_) d_.destroy(s.in), d_.destroy(s.out.b);
    }
    bool init() {
        static const bool skip = [] {  // (testing, MRP_TFRAG_GPU_SKIP=1: the dispatch not made, its vertices never written)
            const char* e = std::getenv(RAC_ENV("MRP_TFRAG_GPU_SKIP"));
            return e != nullptr && std::atoi(e) != 0;
        }();
        skip_ = skip;
        static const bool verify = [] {  // (testing, MRP_TFRAG_GPU_VERIFY=1: each group's vertices compared with the CPU's, VkTfrag's)
            const char* e = std::getenv(RAC_ENV("MRP_TFRAG_GPU_VERIFY"));
            return e != nullptr && std::atoi(e) != 0;
        }();
        verify_ = verify;
        for (Slot& s : slots_) {
            s.in = d_.make_buffer(G::BufferKind::Storage, static_cast<std::uint64_t>(kMaxRecords) * kRecQw * 16);
            s.out.b = d_.make_buffer(G::BufferKind::Vertex, kOutBytes);
            if (s.in == nullptr || s.out.b == nullptr || s.in->ptr == nullptr) return false;
            s.out.ptr = s.out.b->ptr, s.out.size = s.out.b->size;
        }
        return true;
    }
    bool verify() const override { return verify_; }
    void begin(int slot) {  // (the slot's fence passed)
        Slot& s = slots_[static_cast<std::size_t>(slot)];
        if (verify_) check(slot);
        s.expect.clear();
        s.n = s.verts = 0;
        s.serial = 0;
    }
    std::uint32_t add(int slot, const R::mrp::TfragDraw& d, std::uint64_t xyoff, bool flat, bool& fresh) override {
        Slot& s = slots_[static_cast<std::size_t>(slot)];
        fresh = false;
        if (s.serial == d.serial && s.serial != 0) return xyoff == s.xyoff && flat == s.flat ? s.first : UINT32_MAX;
        const std::uint32_t nv = 3 * d.l.ntris;
        if (s.n >= kMaxRecords || (static_cast<std::uint64_t>(s.verts) + nv) * kVertexBytes > s.out.size) {
            ++st_full_;
            return UINT32_MAX;
        }
        auto* q = reinterpret_cast<std::uint32_t*>(s.in->ptr + static_cast<std::uint64_t>(s.n) * kRecQw * 16);
        const std::uint32_t head[8] = {d.r.start, d.r.base, s.verts, d.l.ntris, static_cast<std::uint32_t>(xyoff & 0xffff),
                                       static_cast<std::uint32_t>((xyoff >> 32) & 0xffff), flat ? 1u : 0u,
                                       R::hooks().world_native_on() && !verify_ ? 1u : 0u};
        std::memcpy(q, head, sizeof head);
        std::memcpy(q + 8, d.r.image, sizeof d.r.image);
        std::memcpy(q + 8 + sizeof d.r.image / 4, d.r.consts, sizeof d.r.consts);
        s.first = s.verts;
        s.serial = d.serial;
        s.xyoff = xyoff;
        s.flat = flat;
        s.verts += nv;
        ++s.n;
        ++st_records_;
        st_tris_ += d.l.ntris;
        fresh = true;
        return s.first;
    }
    void expect(int slot, const R::mrp::TfragDraw& d, std::uint32_t group, std::uint32_t first, std::uint64_t xyoff, bool flat) override {
        thread_local std::vector<rac::gs::Vertex> tv;
        thread_local std::vector<std::uint8_t> adc;
        tv.clear(), adc.clear();
        if (!R::mrp::tfrag_triangles(d, group, xyoff, flat, tv, &adc)) return;
        Expect e;
        e.first = first;
        e.v.resize(tv.size() * 8);
        for (std::size_t i = 0; i < tv.size(); ++i) {
            const rac::gs::Vertex& v = adc[i / 3] != 0 ? tv[i / 3 * 3 + 2] : tv[i];  // (ADC: degenerate, its last vertex thrice)
            std::uint32_t* o = &e.v[i * 8];
            const float fog = static_cast<float>(v.fog);
            std::memcpy(&o[0], &v.x, 4);
            std::memcpy(&o[1], &v.y, 4);
            o[2] = v.z;
            o[3] = static_cast<std::uint32_t>(v.r) | static_cast<std::uint32_t>(v.g) << 8 | static_cast<std::uint32_t>(v.b) << 16 |
                   static_cast<std::uint32_t>(v.a) << 24;
            std::memcpy(&o[4], &v.s, 4);
            std::memcpy(&o[5], &v.t, 4);
            std::memcpy(&o[6], &v.q, 4);
            std::memcpy(&o[7], &fog, 4);
        }
        slots_[static_cast<std::size_t>(slot)].expect.push_back(std::move(e));
    }
    void fit(const R::mrp::TfragDraw& d, double sums[5]) override {  // (VkTfrag::fit's, word for word)
        const std::uint32_t* img = d.r.image;
        auto f = [](std::uint32_t u) {
            float x;
            std::memcpy(&x, &u, 4);
            return static_cast<double>(x);
        };
        const std::uint32_t common = img[0] & 0xffff, recs = img[1 * 4 + 2] & 0xffff;
        const double c0x = f(d.r.consts[0]), c5z = f(d.r.consts[5 * 4 + 2]);
        for (std::uint32_t k = 0; k < std::min(common, 4u); ++k) {
            const std::uint32_t a = recs + 2 * k;
            if (a >= R::mrp::kTfragImageQw) break;
            double p[2];
            for (int l = 0; l < 2; ++l) {  // (the view's z and w lanes)
                const std::uint32_t c = static_cast<std::uint32_t>(2 + l);
                p[l] = f(img[8 * 4 + c]) + f(img[5 * 4 + c]) * static_cast<std::int32_t>(img[a * 4]) +
                       f(img[6 * 4 + c]) * static_cast<std::int32_t>(img[a * 4 + 1]) + f(img[7 * 4 + c]) * static_cast<std::int32_t>(img[a * 4 + 2]);
            }
            const double q = c0x / p[1];
            if (!(q > 0.0) || !std::isfinite(q)) continue;
            const double zx = (p[0] * q + c5z) * 16.0;
            if (!(zx >= 0.0 && zx < 2147483648.0)) continue;
            const double z = static_cast<double>((static_cast<std::uint32_t>(zx) >> 4) & 0xffffff);
            sums[0] += 1;
            sums[1] += q;
            sums[2] += z;
            sums[3] += q * q;
            sums[4] += q * z;
        }
    }
    const R::GsBuffer* out(int slot) override { return &slots_[static_cast<std::size_t>(slot)].out; }
    void check(int slot) {
        const auto& s = slots_[static_cast<std::size_t>(slot)];
        if (s.expect.empty() || s.out.ptr == nullptr) return;
        const auto* g = reinterpret_cast<const std::uint32_t*>(s.out.ptr);
        for (const Expect& e : s.expect) {
            const std::size_t nv = e.v.size() / 8;
            for (std::size_t i = 0; i < nv; ++i) {
                const std::uint32_t* a = g + (static_cast<std::size_t>(e.first) + i) * 8;
                const std::uint32_t* b = &e.v[i * 8];
                ++st_checked_;
                if (std::memcmp(a, b, 32) != 0) {
                    if (st_bad_ < 20)
                        std::fprintf(stderr, "[mrp-tfrag-gpu] vertex differs: gpu %08x %08x %06x %08x st %08x %08x %08x fog %08x; cpu %08x %08x %06x %08x st %08x %08x %08x fog %08x\n",
                                     a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
                    ++st_bad_;
                }
            }
        }
        if (st_checked_ >= next_) {
            std::fprintf(stderr, "[mrp-tfrag-gpu] %llu vertices checked, %llu different\n", static_cast<unsigned long long>(st_checked_),
                         static_cast<unsigned long long>(st_bad_));
            next_ = st_checked_ * 2;
        }
    }
    void report(std::uint64_t vsync) override {
        std::fprintf(stderr, "[mrp-tfrag-gpu] vsync %llu: %llu records, %llu triangles on the GPU; %llu groups on the CPU (%llu %llu %llu %llu), %llu records without room\n",
                     static_cast<unsigned long long>(vsync), static_cast<unsigned long long>(st_records_), static_cast<unsigned long long>(st_tris_),
                     static_cast<unsigned long long>(st_cpu_), static_cast<unsigned long long>(st_cpu_why_[0]), static_cast<unsigned long long>(st_cpu_why_[1]),
                     static_cast<unsigned long long>(st_cpu_why_[2]), static_cast<unsigned long long>(st_cpu_why_[3]), static_cast<unsigned long long>(st_full_));
        st_records_ = st_tris_ = st_cpu_ = st_full_ = 0;
        for (std::uint64_t& w : st_cpu_why_) w = 0;
    }
    // the slot's records worked out, in its prologue: one dispatch (a workgroup a record), then its barrier (false: none)
    bool record(int slot) {
        Slot& s = slots_[static_cast<std::size_t>(slot)];
        if (s.n == 0 || skip_) return false;
        if (!d_.begin_prologue()) {
            static bool told = false;
            if (!told) told = true, std::fprintf(stderr, "[gs-facade] the tfrags' dispatch refused (no slot prologue): their vertices unwritten\n");
            return false;
        }
        G::Bindings b;
        b.buffers[0] = s.in;
        b.buffers[1] = s.out.b;
        const std::uint32_t first = 0;
        std::memcpy(b.push, &first, 4);
        b.push_size = 4;
        d_.dispatch(kTfragComp, b, s.n, 1, 1);
        d_.barrier_compute_to_draw();
        d_.end_prologue();
        return true;
    }

private:
    struct Expect {
        std::uint32_t first = 0;
        std::vector<std::uint32_t> v;  // 8 words a vertex, as the shader writes them
    };
    struct Slot {
        G::Buffer* in = nullptr;
        ABuf out;
        std::vector<Expect> expect;
        std::uint32_t n = 0, verts = 0, first = 0;
        std::uint64_t serial = 0, xyoff = 0;
        bool flat = false;
    };
    G::Device& d_;
    Slot slots_[R::kGsSlots];
    bool skip_ = false, verify_ = false;
    std::uint64_t st_records_ = 0, st_tris_ = 0, st_full_ = 0, st_checked_ = 0, st_bad_ = 0, next_ = 1;
};
#endif

class FacadeGsDevice final : public R::GsDevice {
public:
    FacadeGsDevice(G::Device& d, std::vector<G::ShaderBlob> blobs) : d_(d), blobs_(std::move(blobs)) {}
    FacadeGsDevice(std::unique_ptr<G::Device> own, std::vector<G::ShaderBlob> blobs)
        : own_(std::move(own)), d_(*own_), blobs_(std::move(blobs)) {}
    ~FacadeGsDevice() override {
        for (AoSet& st : ao_sets_)
            for (G::Image* im : {st.pyr, st.occ, st.tmp}) d_.destroy(im);
        for (const AoDead& dd : ao_dead_) d_.destroy(dd.im);
    }

    bool init(bool tie, bool tie_verify, std::string& error) override {
        G::VertexLayout l;  // (GsVertex: gs_vert.glsl's inputs)
        l.stride = sizeof(R::GsVertex);
        l.count = 5;
        l.attrs[0] = {0, G::VertexFormat::F32x2, 0};
        l.attrs[1] = {1, G::VertexFormat::U32x1, 8};
        l.attrs[2] = {2, G::VertexFormat::U8x4Norm, 12};
        l.attrs[3] = {3, G::VertexFormat::F32x3, 16};
        l.attrs[4] = {4, G::VertexFormat::F32x1, 28};
        layouts_[0] = l;
        G::VertexLayout r;  // (2: a tie vertex's ref, tie_main.glsl's in_ref)
        r.stride = 8;
        r.count = 1;
        r.attrs[0] = {0, G::VertexFormat::U32x2, 0};
        layouts_[1] = r;
        G::VertexLayout in;  // (3: instanced, mrp_tie_inst.vert's in_inst from each instance's word, in_vref from each vertex's)
        in.stride = 4;
        in.count = 2;
        in.attrs[0] = {0, G::VertexFormat::U32x1, 0, 1};
        in.attrs[1] = {1, G::VertexFormat::U32x1, 0, 0};
        in.stride1 = 4;
        in.instance1 = 1;
        layouts_[2] = in;
        G::ShaderTable t{blobs_.data(), static_cast<std::uint32_t>(blobs_.size()), layouts_, 3};
        if (!d_.init(t, R::kGsSlots, error)) return false;
        caps_.fetch = caps_.dst_read = d_.caps().dst_read;
        // (a CLUT with the draw: rac2's device has it only where the push constants hold it -- 1120 bytes; Vulkan's desktop
        // drivers have 256 --, so its pictures come from expanded textures, with their mips in the MRP's frame (T8 drawn through
        // its CLUT has none: its far texels alias). The facade follows; FACADE_PALETTE=1: the CLUT always, as the inline data)
        static const bool pal = [] {
            const char* e = std::getenv(RAC_ENV("FACADE_PALETTE"));
            return e != nullptr && std::atoi(e) != 0;
        }();
        caps_.palette = pal;
        caps_.early_z = true;
        caps_.indexed = d_.caps().indexed;
        caps_.cell_vertex = true;  // (rac2's shaders: gs_vert.glsl / gs_main.glsl's v_cell and the crisp filter)
        caps_.tie = tie && !tie_verify && has(kTie);  // (the check's vertices, three words: not here)
        caps_.simple = has(kSimple) && has(kSimpleEarly);
        return true;
    }
    const R::GsCaps& caps() const override { return caps_; }
#ifdef RAC_GS_GPU_SCENE
    G::Device* scene_device() override { return &d_; }
#endif
    const char* tag() const override { return "gs-facade"; }

    R::GsBuffer* make_buffer(R::GsBufferKind kind, std::uint64_t size) override {
        G::BufferKind k = G::BufferKind::Storage;
        switch (kind) {
        case R::GsBufferKind::Vertex: k = G::BufferKind::Vertex; break;
        case R::GsBufferKind::Staging: k = G::BufferKind::Staging; break;
        case R::GsBufferKind::Storage: k = G::BufferKind::Storage; break;
        case R::GsBufferKind::Readback: k = G::BufferKind::Readback; break;
        case R::GsBufferKind::Index: k = G::BufferKind::Index; break;
        }
        G::Buffer* b = d_.make_buffer(k, size);
        if (b == nullptr) return nullptr;
        auto* a = new ABuf;
        a->b = b;
        a->ptr = b->ptr;
        a->size = b->size;
        return a;
    }
    void destroy(R::GsBuffer* b) override {
        if (b == nullptr) return;
        d_.destroy(fb(b));
        delete static_cast<ABuf*>(b);
    }
    R::GsImage* make_image(R::GsImageKind kind, std::uint32_t w, std::uint32_t h) override {
        G::ImageKind k;
        switch (kind) {
        case R::GsImageKind::Target:
        case R::GsImageKind::Copy: k = G::ImageKind::Target; break;
        case R::GsImageKind::Depth: k = G::ImageKind::Depth; break;
        case R::GsImageKind::Texture: k = G::ImageKind::Texture; break;
        case R::GsImageKind::Present: k = G::ImageKind::Picture; break;
        case R::GsImageKind::MrpTarget: if (!caps_.mrp) return nullptr; k = G::ImageKind::Target; break;
        case R::GsImageKind::MrpDepth: if (!caps_.mrp) return nullptr; k = G::ImageKind::Depth; break;
        default: return nullptr;
        }
        G::Image* im = d_.make_image(k, w, h, 1, 1);
        if (im == nullptr) return nullptr;
        auto* a = new AImg;
        a->im = im;
        a->kind = kind;
        a->w = w;
        a->h = h;
        return a;
    }
    void destroy(R::GsImage* im) override {
        if (im == nullptr) return;
        d_.destroy(fi(im));
        delete static_cast<AImg*>(im);
    }
    const void* picture(R::GsImage* present) override { return d_.picture(fi(present)); }
    bool set_tie_buffers(int slot, R::GsBuffer* templates, R::GsBuffer* instances, R::GsBuffer*) override {
        if (!caps_.tie || slot < 0 || slot >= R::kGsSlots) return false;
        tie_bufs_[slot][0] = templates, tie_bufs_[slot][1] = instances;
        return true;
    }
    void use_tie(bool on) override { tie_on_ = on; }

    void wait_slot(int slot) override { d_.wait_slot(slot); }
    void begin_slot(int slot) override {
        d_.begin_slot(slot);
        slot_ = slot;
        for (std::size_t i = 0; i < ao_dead_.size();) {  // (the AO's images put out of use: freed once no slot can still draw with them)
            if (--ao_dead_[i].starts > 0) {
                ++i;
                continue;
            }
            d_.destroy(ao_dead_[i].im);
            ao_dead_.erase(ao_dead_.begin() + static_cast<std::ptrdiff_t>(i));
        }
#if RAC_GS_GPU_MRP
        if (tfrag_) tfrag_->begin(slot);
#endif
    }
    std::uint64_t submit_slot(int slot) override {
#if RAC_GS_GPU_MRP
        if (tfrag_) tfrag_->record(slot);  // (the tfrags' vertices, before the drawing: the slot's prologue)
#endif
        return d_.submit_slot(slot);
    }
    void wait_idle() override { d_.wait_idle(); }

    void clear_texture(R::GsImage* tex) override {
        const float black[4] = {0, 0, 0, 0};
        d_.clear_image(fi(tex), black);
        d_.sample(fi(tex));
        used(tex, true);
    }
    void clear_depth(R::GsImage* depth) override {
        d_.clear_depth(fi(depth), 0.0f);
        used(depth, false);
    }
    void upload_rows(R::GsImage* target, R::GsImage* copy, const R::GsBuffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0,
                     std::uint32_t y1, float sx, float sy) override {
        const std::uint32_t h = y1 - y0;
        used(target, false);
        if (sx == 1.0f && sy == 1.0f) {
            d_.upload_rect(fi(target), {0, static_cast<std::int32_t>(y0), w, h}, fb(src), off);
            return;
        }
        // through the copy (unscaled, at its top), blitted up
        d_.upload_rect(fi(copy), {0, 0, w, h}, fb(src), off);
        used(copy, false);
        const auto cw = static_cast<std::int32_t>(target->w), ch = static_cast<std::int32_t>(target->h);
        const std::int32_t dy0 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, ch);
        const std::int32_t dx1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, cw);
        const std::int32_t dy1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, ch);
        d_.blit_image(fi(copy), {0, 0, w, h}, fi(target), {0, dy0, static_cast<std::uint32_t>(dx1), static_cast<std::uint32_t>(dy1 - dy0)}, false);
    }
    void copy_regions(R::GsImage* target, R::GsImage* copy, const std::vector<R::GsRect>& regions) override {
        std::vector<G::CopyRegion> r(regions.size());
        for (std::size_t i = 0; i < regions.size(); ++i) r[i] = {regions[i].x, regions[i].y, regions[i].x, regions[i].y, regions[i].w, regions[i].h};
        if (!r.empty()) d_.copy_regions(fi(target), fi(copy), r.data(), static_cast<std::uint32_t>(r.size()));
        d_.sample(fi(copy));
        used(target, false), used(copy, true);
    }
    void read_rows(R::GsImage* target, R::GsImage* copy, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float sy, R::GsBuffer* dst) override {
        G::Image* src = fi(target);
        used(target, false);
        if (sx != 1.0f || sy != 1.0f) {  // down to 1x through the copy
            const auto cw = static_cast<std::int32_t>(target->w), ch = static_cast<std::int32_t>(target->h);
            const std::int32_t sy0 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, ch);
            const std::int32_t sx1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, cw);
            const std::int32_t sy1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, ch);
            d_.blit_image(src, {0, sy0, static_cast<std::uint32_t>(sx1), static_cast<std::uint32_t>(sy1 - sy0)}, fi(copy),
                          {0, static_cast<std::int32_t>(y0), w, y1 - y0}, false);
            src = fi(copy);
            used(copy, false);
        }
        d_.read_rect(src, {0, static_cast<std::int32_t>(y0), w, y1 - y0}, fb(dst), 0);
    }
    void upload_texture(R::GsImage* tex, const R::GsBuffer* src, std::uint64_t off) override {
        const bool open = rendering_;
        if (open) d_.end_rendering();
        d_.upload_image(fi(tex), 0, 0, fb(src), off);
        d_.sample(fi(tex));
        used(tex, true);
        if (open) resume();
    }
    void begin_rendering(R::GsImage* target, R::GsImage* depth) override {
        target_ = target;
        depth_ = depth;
        used(target, false), used(depth, false);
        resume();
    }
    void end_rendering() override {
        d_.end_rendering();
        rendering_ = false;
    }
    bool draw(const R::GsDrawKey& k, const R::GsBuffer* vb, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) override {
        G::PipeKey pk;
        G::Bindings b;
        if (!key(k, vb, pal, pk, b)) return false;
        d_.set_scissor({k.sc.x, k.sc.y, k.sc.w, k.sc.h});
        if (pk.reads_target && d_.caps().dst_read_copies) b.reach = reach(k, vb, first, count);
        return d_.draw(pk, b, first, count);
    }
    bool draw_indexed(const R::GsDrawKey& k, const R::GsBuffer* vb, const R::GsBuffer* ib, std::uint32_t first, std::uint32_t count,
                      const std::uint32_t* pal) override {
        G::PipeKey pk;
        G::Bindings b;
        if (!key(k, vb, pal, pk, b)) return false;
        d_.set_scissor({k.sc.x, k.sc.y, k.sc.w, k.sc.h});
        return d_.draw_indexed(pk, b, fb(ib), first, count, 0);
    }
    bool draw_instanced(const R::GsDrawKey& k, const R::GsBuffer* refs, const R::GsBuffer* ib, const R::GsBuffer* inst, std::uint32_t first,
                        std::uint32_t count, std::int32_t vbase, std::uint32_t first_inst, std::uint32_t ninst, const std::uint32_t* pal) override {
        if ((k.pipe & R::kGsPipeInst) == 0) return false;
        G::PipeKey pk;
        G::Bindings b;
        if (!key(k, refs, pal, pk, b)) return false;
        b.vertices1 = fb(inst);
        d_.set_scissor({k.sc.x, k.sc.y, k.sc.w, k.sc.h});
        return d_.draw_instanced(pk, b, fb(ib), first, count, vbase, first_inst, ninst);
    }
    void present_copy(R::GsImage* target, R::GsImage* shown, std::int32_t sx, std::int32_t sy, std::int32_t w, std::int32_t h) override {
        const float black[4] = {0, 0, 0, 0};
        d_.clear_image(fi(shown), black);
        if (w > 0 && h > 0) {
            const G::CopyRegion r{sx, sy, 0, 0, static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)};
            d_.copy_regions(fi(target), fi(shown), &r, 1);
        }
        d_.sample(fi(shown));
        used(target, false), used(shown, true);
    }
    void present_upload(R::GsImage* shown, const R::GsBuffer* src, std::uint64_t off) override {
        d_.upload_rect(fi(shown), {0, 0, shown->w, shown->h}, fb(src), off);
        d_.sample(fi(shown));
        used(shown, true);
    }
    void read_image(R::GsImage* im, R::GsBuffer* dst) override {
        d_.read_image(fi(im), fb(dst), 0);
        used(im, false);
    }

    // ---- the MRP's frame (G4.4): its pipelines' vertex shaders among the blobs, its images, its operations ----
    bool init_mrp(bool tie_verify, std::string& error) override {
        if (!has(kMrpGs) || !has(kMrpGsz)) {
            error = "the facade's shaders without mrp_gs.vert and mrp_gsz.vert";
            return false;
        }
        caps_.mrp = true;
        if (caps_.tie && !has(kMrpTie)) caps_.tie = false;  // (the MRP's ties: mrp_tie.vert, or none on the GPU)
        caps_.instanced = caps_.tie && !tie_verify && has(kMrpTieInst) && d_.caps().instanced;
        caps_.ao = has(kMrpAo) && has(kMrpMxaoPyr) && has(kMrpMxao) && has(kMrpAoBlur) && d_.caps().color_formats;
        // (present_view: an MrpTarget published as the picture, its top rows shown -- the window's renderer samples GpuPicture::v1 of
        // it; picture() of a Target is its image and view, present_end samples it)
        caps_.present_view = std::getenv(RAC_ENV("FACADE_PRESENT_VIEW")) == nullptr || std::atoi(std::getenv(RAC_ENV("FACADE_PRESENT_VIEW"))) != 0;
#if RAC_GS_GPU_MRP
        const char* e = std::getenv(RAC_ENV("MRP_TFRAG_GPU"));
        if ((e == nullptr || std::atoi(e) != 0) && has(kTfragComp) && d_.caps().prologue && d_.caps().compute) {
            tfrag_ = std::make_unique<FacadeTfrag>(d_);
            if (!tfrag_->init()) tfrag_.reset();
            std::fprintf(stderr, "[gs-facade] the tfrags' vertices: %s\n", tfrag_ ? "the GPU's (mrp_tfrag.comp)" : "made on the CPU (its buffers failed)");
        }
#endif
        return true;
    }
#if RAC_GS_GPU_MRP
    R::GsTfrag* tfrag() override { return tfrag_.get(); }
#endif
    void clear_target(R::GsImage* t) override {
        const float black[4] = {0, 0, 0, 0};
        outside([&] { d_.clear_image(fi(t), black); });
        used(t, false);
    }
    void copy_image(R::GsImage* src, R::GsRect r, R::GsImage* dst, std::int32_t dx, std::int32_t dy) override {
        if (r.w > 0 && r.h > 0) {
            const G::CopyRegion c{r.x, r.y, dx, dy, r.w, r.h};
            outside([&] { d_.copy_regions(fi(src), fi(dst), &c, 1); });
        }
        used(src, false), used(dst, false);
    }
    void blit_image(R::GsImage* src, R::GsRect s, R::GsImage* dst, R::GsRect d, bool linear) override {
        if (s.w > 0 && s.h > 0 && d.w > 0 && d.h > 0)
            outside([&] { d_.blit_image(fi(src), {s.x, s.y, s.w, s.h}, fi(dst), {d.x, d.y, d.w, d.h}, linear); });
        used(src, false), used(dst, false);
    }
    void sample(R::GsImage* im) override {
        if (static_cast<const AImg*>(im)->sampled) return;
        outside([&] { d_.sample(fi(im)); });
        used(im, true);
    }
    bool sampled(const R::GsImage* im) const override { return static_cast<const AImg*>(im)->sampled; }
    void present_begin(R::GsImage* shown, bool clear) override {
        if (clear) {
            const float black[4] = {0, 0, 0, 0};
            outside([&] { d_.clear_image(fi(shown), black); });
        }
        used(shown, false);
    }
    void present_end(R::GsImage* shown) override { sample(shown); }

    // The MRP's ambient occlusion (G4.4d): rac2's VkGsDevice::ambient_occlusion pass for pass, on the facade's calls -- the
    // pyramid's level 1 from the depth, its levels below by linear blits (make_mips), the occlusion, the blur across and
    // down, the last multiplying the target's region (MXAO 1/2: at the occlusion's size, then the upsample)
    bool ambient_occlusion(R::GsImage* gc, R::GsImage* gd, const R::GsAo& ao) override {
        if (!caps_.ao || ao.w < 8 || ao.h < 8 || gc == nullptr || gd == nullptr) return false;
        if (ao.shader != 5) return false;  // (MXAO only: the other modes are rac2's device's, rac/look/params.h)
        const std::uint32_t aw = ao.half ? std::max(4u, ao.w / 2) : ao.w, ah = ao.half ? std::max(4u, ao.h / 2) : ao.h;
        static const int blur_full = [] {  // (rac2's RAC2_AO_BLUR_FULL: 1 the blur at the target's size; 2 the two by turns)
            const char* e = std::getenv(RAC_ENV("AO_BLUR_FULL"));
            return e != nullptr ? std::atoi(e) : 0;
        }();
        static unsigned turn = 0;
        const bool small = ao.half && (blur_full == 0 || (blur_full == 2 && (++turn & 1) != 0));
        const std::uint32_t tw = small ? aw : ao.w, th = small ? ah : ao.h;
        const G::ImageKind okind = small ? G::ImageKind::ColorRG16F : G::ImageKind::ColorR8;
        std::uint32_t levels = 1;  // (the pyramid: levels 1 to 4 of the occlusion's size, fewer for a small one)
        while (levels < 5 && (aw >> levels) >= 4 && (ah >> levels) >= 4) ++levels;
        const std::uint32_t pmips = std::max(1u, levels - 1);
        // this size's images: the set made for it, else an unused one, else the one used longest ago
        AoSet* set = nullptr;
        for (AoSet& st : ao_sets_)
            if (st.occ != nullptr && st.occ->w == aw && st.occ->h == ah && st.occ->kind == okind && st.tmp->w == tw && st.tmp->h == th &&
                st.pyr->mips == pmips)
                set = &st;
        if (set == nullptr)
            for (AoSet& st : ao_sets_)
                if (set == nullptr || (set->occ != nullptr && (st.occ == nullptr || st.used < set->used))) set = &st;
        set->used = ++ao_use_;
        if (!ao_image(set->pyr, G::ImageKind::ColorF16, std::max(1u, aw / 2), std::max(1u, ah / 2), pmips) || !ao_image(set->occ, okind, aw, ah, 1) ||
            !ao_image(set->tmp, okind, tw, th, 1))
            return false;
        G::Image *pyr = set->pyr, *occ = set->occ, *tmp = set->tmp, *color = fi(gc), *depth = fi(gd);
        struct Push {
            float dmap[4], proj[4], param[4], param2[4], lin[4], blur[4];
        } pu{};
        static_assert(sizeof(Push) == 96 && sizeof(Push) <= G::kPushBytes);
        pu.dmap[2] = static_cast<float>(ao.w) / static_cast<float>(depth->w);
        pu.dmap[3] = static_cast<float>(ao.h) / static_cast<float>(depth->h);
        pu.proj[0] = ao.cx, pu.proj[1] = ao.cy, pu.proj[2] = ao.fx, pu.proj[3] = ao.fy;
        pu.param[0] = ao.radius, pu.param[1] = ao.strength, pu.param[2] = ao.bias, pu.param[3] = static_cast<float>(levels - 1);
        pu.param2[0] = ao.bounce, pu.param2[1] = 30.0f, pu.param2[2] = 1.0f / static_cast<float>(aw), pu.param2[3] = 1.0f / static_cast<float>(ah);
        pu.lin[0] = ao.depth, pu.lin[2] = static_cast<float>(aw), pu.lin[3] = static_cast<float>(ah);
        // one pass: a triangle over (0, 0, w, h) of `into` (no depth), the depth at binding 9 (nearest), `src` at 11 (linear)
        auto pass = [&](G::Image* into, std::uint32_t w, std::uint32_t h, G::ShaderId fs, int blend, G::Image* src) {
            d_.begin_rendering(into, nullptr, nullptr, nullptr);
            d_.set_viewport(0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1);
            d_.set_scissor({0, 0, w, h});
            G::PipeKey pk;
            pk.vs = kMrpAo;
            pk.fs = fs;
            if (blend == 1) {  // (the target's colour times the occlusion, its alpha kept: rac2's ao_mul_pipe_)
                pk.blend = 1;
                pk.blend_op = 0;  // (ADD)
                pk.src = 0, pk.dst = 2;  // (ZERO, SRC_COLOR)
                pk.src_a = 0, pk.dst_a = 1;
                pk.write_mask = 7;
            }
            G::Bindings b;
            b.frame = depth;
            b.frame1 = src;
            b.frame1_sampler.linear = 1;
            std::memcpy(b.push, &pu, sizeof pu);
            b.push_size = sizeof pu;
            d_.draw(pk, b, 0, 3);
            d_.end_rendering();
        };
        d_.sample(depth);
        pass(pyr, pyr->w, pyr->h, kMrpMxaoPyr, 0, nullptr);  // (rac2's second binding here: the occlusion's image, unread)
        d_.make_mips(pyr);
        pass(occ, aw, ah, kMrpMxao, 0, pyr);
        d_.sample(occ);
        pu.blur[0] = 1.0f / static_cast<float>(aw);
        pu.lin[1] = small ? 1.0f : 0.0f;
        pass(tmp, tw, th, kMrpAoBlur, 0, occ);
        d_.sample(tmp);
        pu.blur[0] = 0.0f;
        pu.blur[1] = 1.0f / static_cast<float>(th);
        if (small) {
            pass(occ, aw, ah, kMrpAoBlur, 0, tmp);
            d_.sample(occ);
            pu.blur[1] = 0.0f;
            pu.blur[3] = 1.0f;
            pu.lin[1] = 0.0f;
        }
        pass(color, ao.w, ao.h, kMrpAoBlur, ao.show ? 0 : 1, small ? occ : tmp);
        used(gc, false), used(gd, true);
        return true;
    }

private:
    // (the AO's images, a set per size: the game's 3D and a cutscene's smaller target both take the occlusion each vsync; a set
    // put out of use freed kGsSlots + 1 slot starts later, as rac2's: one freed while a slot still drew with it lost the device)
    struct AoSet {
        G::Image *pyr = nullptr, *occ = nullptr, *tmp = nullptr;
        std::uint64_t used = 0;
    };
    struct AoDead {
        G::Image* im;
        int starts;
    };
    std::array<AoSet, 4> ao_sets_{};
    std::uint64_t ao_use_ = 0;
    std::vector<AoDead> ao_dead_;
    bool ao_image(G::Image*& im, G::ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t mips) {
        if (im != nullptr && im->w == w && im->h == h && im->mips == mips && im->kind == kind) return true;
        if (im != nullptr) ao_dead_.push_back({im, R::kGsSlots + 1});
        im = d_.make_image(kind, w, h, 1, mips);
        return im != nullptr;
    }
    bool has(G::ShaderId id) const {
        for (const G::ShaderBlob& b : blobs_)
            if (b.id == id) return true;
        return false;
    }
    template <class F>
    void outside(F f) {  // (an operation outside a rendering, as upload_texture's: the rendering ended, then begun again)
        const bool open = rendering_;
        if (open) d_.end_rendering();
        f();
        if (open) resume();
    }
    void resume() {
        d_.begin_rendering(fi(target_), fi(depth_), nullptr, nullptr);
        d_.set_viewport(0, 0, static_cast<float>(target_->w), static_cast<float>(target_->h), 0, 1);
        rendering_ = true;
        used(target_, false), used(depth_, false);
    }
    // The target's pixels a draw of the GS's vertices can touch, a pixel more on each side (gs_vert.glsl's positions; empty: not known)
    G::Rect reach(const R::GsDrawKey& k, const R::GsBuffer* vb, std::uint32_t first, std::uint32_t count) const {
        constexpr std::uint32_t kMost = 4096;  // (the vertices are read back from memory the CPU writes: slow for many)
        const bool clip = (k.pipe & R::kGsPipeMrp) != 0 && (k.push.flags & (1u << 29)) != 0;
        if (clip || (k.pipe & R::kGsPipeTie) != 0 || vb == nullptr || vb->ptr == nullptr || count == 0 || count > kMost) return {};
        const std::uint8_t* at = vb->ptr + std::uint64_t{first} * sizeof(R::GsVertex);
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
        for (std::uint32_t i = 0; i < count; ++i) {
            float p[2];
            std::memcpy(p, at + std::uint64_t{i} * sizeof(R::GsVertex), sizeof p);
            for (int a = 0; a < 2; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
        }
        const float side[2] = {static_cast<float>(target_->w), static_cast<float>(target_->h)};
        std::int32_t from[2], to[2];
        for (int a = 0; a < 2; ++a) {
            const float scale = k.push.target[a] * 0.5f * side[a];
            from[a] = static_cast<std::int32_t>(std::clamp((lo[a] + 0.5f) * scale - 2.0f, 0.0f, side[a]));
            to[a] = static_cast<std::int32_t>(std::clamp((hi[a] + 0.5f) * scale + 2.0f, 0.0f, side[a]));
            to[a] = std::max(to[a], from[a] + 1);
        }
        return {from[0], from[1], static_cast<std::uint32_t>(to[0] - from[0]), static_cast<std::uint32_t>(to[1] - from[1])};
    }
    bool key(const R::GsDrawKey& k, const R::GsBuffer* vb, const std::uint32_t* pal, G::PipeKey& pk, G::Bindings& b) const {
        const std::uint32_t p = k.pipe;
        const bool tie = (p & R::kGsPipeTie) != 0, mrp = (p & R::kGsPipeMrp) != 0, inst = tie && mrp && (p & R::kGsPipeInst) != 0;
        if ((p & R::kGsPipeSimple) != 0 && !caps_.simple) return false;
        if ((mrp || (p & R::kGsPipeMrpZ) != 0) && !caps_.mrp) return false;
        if (tie && (!caps_.tie || !tie_on_ || slot_ < 0)) return false;
        if (inst && !caps_.instanced) return false;
        pk.vs = (p & R::kGsPipeMrpZ) != 0 ? kMrpGsz : tie ? (inst ? kMrpTieInst : mrp ? kMrpTie : kTie) : mrp ? kMrpGs : kVert;
        pk.fs = (p & R::kGsPipeFetch) != 0    ? kFetch
                : (p & R::kGsPipeDst) != 0    ? kDst
                : (p & R::kGsPipeSimple) != 0 ? ((p & R::kGsPipeEarlyZ) != 0 ? kSimpleEarly : kSimple)
                : (p & R::kGsPipeEarlyZ) != 0 ? kEarly
                                              : kFrag;
        pk.blend = static_cast<std::uint8_t>(p & 1u);
        pk.blend_op = static_cast<std::uint8_t>((p >> 1) & 3u);
        pk.src = static_cast<std::uint8_t>((p >> 3) & 31u);
        pk.dst = static_cast<std::uint8_t>((p >> 8) & 31u);
        pk.src_a = 1;  // (VK_BLEND_FACTOR_ONE, ZERO, ADD: rac2's)
        pk.dst_a = 0;
        pk.alpha_op = 1;  // (VK_BLEND_OP_ADD + 1: the alpha's operation is rac2's add even when the colour's subtracts)
        pk.write_mask = static_cast<std::uint8_t>((p >> 13) & 15u);
        pk.depth_test = static_cast<std::uint8_t>(k.cmp + 1);
        pk.depth_write = static_cast<std::uint8_t>(k.dwrite != 0);
        pk.vertex_layout = tie ? (inst ? 3 : 2) : 1;
        if (tie) {
            b.buffers[0] = fb(tie_bufs_[slot_][0]);
            b.buffers[1] = fb(tie_bufs_[slot_][1]);
        }
        pk.reads_target = static_cast<std::uint8_t>(k.pad & 1u);
        b.vertices = fb(vb);
        const bool fetch = (p & R::kGsPipeFetch) != 0;
        b.frame = fetch ? nullptr : fi(k.tex);
        b.frame_sampler.linear = 1;  // (rac2's one sampler: linear, clamped; texelFetch ignores it)
        static_assert(sizeof(R::GsPush) <= G::kPushBytes);
        std::memcpy(b.push, &k.push, sizeof(R::GsPush));
        b.push_size = sizeof(R::GsPush);
        if ((k.pad >> 2) != 0 && pal != nullptr) {
            b.inline_data = pal;
            b.inline_size = R::kGsPalBytes;
        }
        b.blend_const = k.bconst;
        return true;
    }

    std::unique_ptr<G::Device> own_;  // (the owning make_device's: declared first, destroyed last)
    G::Device& d_;
    std::vector<G::ShaderBlob> blobs_;
    G::VertexLayout layouts_[3];
#if RAC_GS_GPU_MRP
    std::unique_ptr<FacadeTfrag> tfrag_;  // (declared after d_: destroyed before it)
#endif
    R::GsBuffer* tie_bufs_[R::kGsSlots][2] = {};
    bool tie_on_ = false;
    int slot_ = -1;
    R::GsCaps caps_;
    R::GsImage* target_ = nullptr;
    R::GsImage* depth_ = nullptr;
    bool rendering_ = false;
};

}  // namespace

std::unique_ptr<R::GsDevice> make_device(G::Device& d, std::vector<G::ShaderBlob> blobs) {
    return std::make_unique<FacadeGsDevice>(d, std::move(blobs));
}

std::unique_ptr<R::GsDevice> make_device(std::unique_ptr<G::Device> d, std::vector<G::ShaderBlob> blobs) {
    if (!d) return nullptr;
    return std::make_unique<FacadeGsDevice>(std::move(d), std::move(blobs));
}

}  // namespace RAC_GS_GPU_DEVICE_NS::facade
