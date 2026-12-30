// rac::gpu::Device on Direct3D 12 (rac/d3d12/gpu_d3d12_device.h), call for call what rac/vk/gpu_vk_device.cpp does.
//
// The objects:
// - buffers in system memory, mapped while they live, written by the CPU and the GPU alike (a custom heap: an upload heap's
//   buffer cannot be a UAV). Each list takes them from COMMON and they fall back to it when the list is done; within a list their
//   state is followed (Buf::Use);
// - images, one state each for all of their subresources, kept from one list to the next in the order they are recorded;
// - one root signature for every shader (Root below), but for which storage buffers are written (GpuShader::uavs) and for an
//   indirect draw's base vertex: a signature per combination, a handful;
// - an image's views in the shader-visible heap for as long as it lives, a sampler table entry for each Sampler there can be:
//   a draw writes no descriptor;
// - a pipeline per PipeKey, the depth's state in it (Direct3D 12 has it nowhere else).
// Each slot has a list and an allocator for its commands and for its prologue, a fence value, a ring in system memory (the inline
// data, the copies whose rows Direct3D 12 wants apart), a few views for its blits.
//
// Clip space: the shaders flip y (spirv_table.py), so that an image's row 0 is its top, as Vulkan's.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>

#include <rac/d3d12/gpu_d3d12_device.h>
#include <rac/facade/index_range.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <climits>

#ifdef RAC_TEXTURE_PACKS
#include <rac/texture_packs/dx_memory.h>
#endif

namespace rac::d3d12 {

namespace {

using namespace rac::gpu;

std::vector<GpuShader>& table() {
    static std::vector<GpuShader> t;
    return t;
}
GpuShader g_blit[3];

constexpr std::uint32_t kStencilStart = 0x80;
constexpr std::uint32_t kViews = 1u << 17;       // the shader-visible heap: the images' views, then the slots' own
constexpr std::uint32_t kSlotViews = 1024;       // (a slot's: a view a blit)
constexpr std::uint32_t kTargets = 8192, kDepths = 4096;  // (the render target and depth views)
constexpr std::uint32_t kSamplers = 64;          // every Sampler there can be (sampler_bits)
constexpr std::uint64_t kChunk = 8ull << 20;     // a slot's ring, by chunks
constexpr std::uint64_t kSubBlock = 32ull << 20, kSubMax = 4ull << 20;
constexpr auto kRead = static_cast<D3D12_RESOURCE_STATES>(kPictureState);

// The root signature's parameters
enum Root : UINT {
    kPush,       // b0 space 30: the push constants
    kBase,       // b1 space 30: the first vertex and instance (gl_VertexIndex counts from it, SV_VertexID from 0)
    kBuffer0,    // t / u 0 .. kBuffers - 1
    kInline = kBuffer0 + kBuffers,  // t10
    kTex, kFrame, kFrame1,          // tables of one view: t8, t9, t11
    kTexSamp, kFrameSamp, kFrame1Samp,  // and of one sampler: s8, s9, s11
    kDst,        // (PipeKey::reads_target) a table of the target's copy: t0 space 1
    kRoots
};
constexpr UINT kTextureReg = kBuffers, kFrameReg = kBuffers + 1, kInlineReg = kBuffers + 2, kFrame1Reg = kBuffers + 3;
constexpr UINT kTables = kRoots - kTex;
constexpr UINT kPushSpace = 30;
constexpr std::uint32_t kIndirectBase = 1u << 31;  // (a root signature's key: kBase a CBV, an indirect draw's)

template <class T>
void drop(T*& p) {
    if (p != nullptr) p->Release();
    p = nullptr;
}

struct Buf final : Buffer {
    ID3D12Resource* r = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS va = 0;
    // its state in the list being recorded (0 the slot's, 1 its prologue, 2 a caller's): COMMON again in each new one
    struct Use {
        std::uint64_t list = 0;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
        bool fixed = false;  // (put there by a barrier: another reading needs one too)
    } use[3];
};
struct Img final : Image {
    ID3D12Resource* r = nullptr;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;  // (as drawn into: a depth's D32)
    std::uint32_t own = D3D12_RESOURCE_STATE_COMMON;
    std::uint32_t* state = &own;  // (a wrapped image's: its owner's)
    bool wrapped = false, depth = false;
    int srv = -1, srv2d = -1;  // (as Bindings sees it; a one-layer Texture also as a 2D one)
    std::vector<int> rtv;      // (a level each)
    std::vector<int> dsv;      // (a layer each, made when first drawn into)
    std::uint32_t sub_key = 0;  // (a Texture in a shared block)
    ID3D12Heap* sub_heap = nullptr;
    std::uint64_t sub_off = 0;
    GpuPicture pic;
};
const Buf* buf(const Buffer* b) { return static_cast<const Buf*>(b); }
Img* img(Image* i) { return static_cast<Img*>(i); }
Img* img(const Image* i) { return static_cast<Img*>(const_cast<Image*>(i)); }

constexpr bool color_kind(ImageKind k) { return k == ImageKind::ColorF16 || k == ImageKind::ColorR8 || k == ImageKind::ColorRG16F; }
constexpr DXGI_FORMAT color_format(ImageKind k) {
    return k == ImageKind::ColorF16   ? DXGI_FORMAT_R16G16B16A16_FLOAT
           : k == ImageKind::ColorR8    ? DXGI_FORMAT_R8_UNORM
           : k == ImageKind::ColorRG16F ? DXGI_FORMAT_R16G16_FLOAT
                                        : DXGI_FORMAT_R8G8B8A8_UNORM;
}
constexpr std::uint32_t format_bytes(DXGI_FORMAT f) { return f == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : f == DXGI_FORMAT_R8_UNORM ? 1 : 4; }
DXGI_FORMAT typeless(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_D32_FLOAT ? DXGI_FORMAT_R32_TYPELESS : f == DXGI_FORMAT_D32_FLOAT_S8X24_UINT ? DXGI_FORMAT_R32G8X24_TYPELESS : f;
}
DXGI_FORMAT sampled(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_D32_FLOAT ? DXGI_FORMAT_R32_FLOAT : f == DXGI_FORMAT_D32_FLOAT_S8X24_UINT ? DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS : f;
}

// PipeKey's numbers (Vulkan's) as Direct3D 12's
D3D12_BLEND blend_factor(std::uint8_t f, bool alpha) {
    static constexpr D3D12_BLEND kC[] = {
        D3D12_BLEND_ZERO,         D3D12_BLEND_ONE,           D3D12_BLEND_SRC_COLOR,    D3D12_BLEND_INV_SRC_COLOR, D3D12_BLEND_DEST_COLOR,
        D3D12_BLEND_INV_DEST_COLOR, D3D12_BLEND_SRC_ALPHA,   D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_DEST_ALPHA,   D3D12_BLEND_INV_DEST_ALPHA,
        D3D12_BLEND_BLEND_FACTOR, D3D12_BLEND_INV_BLEND_FACTOR, D3D12_BLEND_BLEND_FACTOR, D3D12_BLEND_INV_BLEND_FACTOR, D3D12_BLEND_SRC_ALPHA_SAT,
        D3D12_BLEND_SRC1_COLOR,   D3D12_BLEND_INV_SRC1_COLOR, D3D12_BLEND_SRC1_ALPHA,  D3D12_BLEND_INV_SRC1_ALPHA};
    if (alpha) {  // (the alpha's factors are never a colour's in Direct3D: the same value by its alpha)
        if (f == 2 || f == 3 || f == 4 || f == 5) f = static_cast<std::uint8_t>(f + 4);
        if (f == 15 || f == 16) f = static_cast<std::uint8_t>(f + 2);
        if (f == 14) f = 1;
    }
    return f < std::size(kC) ? kC[f] : D3D12_BLEND_ONE;
}
D3D12_BLEND_OP blend_op(std::uint8_t op) { return op < 5 ? static_cast<D3D12_BLEND_OP>(op + 1) : D3D12_BLEND_OP_ADD; }

static_assert(sizeof(PipeKey) == 32, "PipeKey has no padding (its hash and == read its bytes)");
struct Key {
    PipeKey k;
    DXGI_FORMAT color, depth;
    std::uint32_t root;
    std::uint32_t pad = 0;
    bool operator==(const Key& o) const { return std::memcmp(this, &o, sizeof o) == 0; }
};
static_assert(sizeof(Key) == 48);
struct KeyHash {
    std::size_t operator()(const Key& k) const {
        std::uint64_t w[sizeof(Key) / 8], h = 0xcbf29ce484222325ull;
        std::memcpy(w, &k, sizeof w);
        for (std::uint64_t v : w) h = (h ^ v) * 0x9e3779b97f4a7c15ull, h ^= h >> 29;
        return static_cast<std::size_t>(h);
    }
};

unsigned sampler_bits(const Sampler& s) {
    return (s.linear ? 1u : 0u) | (s.mip_linear ? 2u : 0u) | (s.clamp_u ? 4u : 0u) | (s.clamp_v ? 8u : 0u) | (s.anisotropic && s.linear ? 16u : 0u) |
           (s.compare ? 32u : 0u);
}

D3D12_RESOURCE_DESC buffer_desc(std::uint64_t size, bool uav) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    return d;
}

// Views of one kind, given and taken back one by one
struct Heap {
    ID3D12DescriptorHeap* heap = nullptr;
    std::uint32_t inc = 0, next = 0, cap = 0;
    SIZE_T cpu0 = 0;
    std::vector<int> free;
    bool init(ID3D12Device* dev, D3D12_DESCRIPTOR_HEAP_TYPE type, std::uint32_t n, bool visible) {
        D3D12_DESCRIPTOR_HEAP_DESC d{};
        d.Type = type;
        d.NumDescriptors = cap = n;
        d.Flags = visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(dev->CreateDescriptorHeap(&d, IID_PPV_ARGS(&heap)))) return false;
        inc = dev->GetDescriptorHandleIncrementSize(type);
        cpu0 = heap->GetCPUDescriptorHandleForHeapStart().ptr;
        return true;
    }
    int alloc() {
        if (!free.empty()) {
            const int i = free.back();
            free.pop_back();
            return i;
        }
        return next < cap ? static_cast<int>(next++) : -1;
    }
    void give(int i) {
        if (i >= 0) free.push_back(i);
    }
    D3D12_CPU_DESCRIPTOR_HANDLE cpu(int i) const { return {cpu0 + static_cast<SIZE_T>(i) * inc}; }
    D3D12_GPU_DESCRIPTOR_HANDLE gpu(int i) const { return {heap->GetGPUDescriptorHandleForHeapStart().ptr + static_cast<UINT64>(i) * inc}; }
};

class D3d12GpuDevice final : public Device {
public:
    explicit D3d12GpuDevice(const GpuContext& c) : c_(c), dev_(c.device) { dev_->AddRef(); }
    ~D3d12GpuDevice() override;

    bool init(const ShaderTable& shaders, int slots, std::string& error) override;
    const Caps& caps() const override { return caps_; }
    const char* tag() const override { return "gpu-d3d12"; }

    Buffer* make_buffer(BufferKind kind, std::uint64_t size) override;
    void destroy(Buffer* b) override;
    Image* make_image(ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) override;
    void destroy(Image* im) override;
    Image* wrap_image(ImageKind kind, std::uint32_t w, std::uint32_t h, const void* native) override;
    const void* picture(Image* im) override {
        img(im)->pic.image = img(im)->r;
        return &img(im)->pic;
    }
    void warm_pipelines(const PipeKey* keys, std::uint32_t n) override {
        for (std::uint32_t i = 0; i < n; ++i) graphics(keys[i], false);
    }

    void wait_slot(int slot) override;
    void begin_slot(int slot) override;
    std::uint64_t submit_slot(int slot) override;
    void wait_idle() override;
    void begin_external(const void* cmd, int slot, bool fresh) override;
    void end_external() override {
        l_ = nullptr;
        forget_state();
    }
    bool begin_prologue() override;
    void end_prologue() override;
    void set_gpu_time(GpuTimeFn fn, void* user) override { time_fn_ = fn, time_user_ = user; }
    void pass_begin(int lane, const char* name) override;
    void pass_end() override;

    void upload_image(Image* im, std::uint32_t layer, std::uint32_t mip, const Buffer* src, std::uint64_t off) override;
    void upload_rect(Image* im, Rect r, const Buffer* src, std::uint64_t off) override;
    void clear_image(Image* im, const float rgba[4]) override;
    void clear_depth(Image* depth, float value) override;
    void copy_regions(Image* src, Image* dst, const CopyRegion* r, std::uint32_t n) override;
    void blit_image(Image* src, Rect s, Image* dst, Rect d, bool linear) override;
    void read_image(Image* im, Buffer* dst, std::uint64_t off) override { read_rect(im, {0, 0, im->w, im->h}, dst, off); }
    void read_rect(Image* im, Rect r, Buffer* dst, std::uint64_t off) override;
    void sample(Image* im) override { to(*img(im), kRead); }
    void make_mips(Image* im) override;

    void dispatch(ShaderId cs, const Bindings& b, std::uint32_t gx, std::uint32_t gy, std::uint32_t gz) override;
    void barrier_compute_to_draw() override;

    void begin_rendering(Image* target, Image* depth, const float* clear_rgba, const float* clear_depth) override;
    void end_rendering() override { rendering_ = false; }
    bool begin_depth(Image* map, std::uint32_t layer, const float* clear) override;
    bool join_rendering(std::uint32_t colour, std::uint32_t depth, std::uint32_t stencil) override;
    void leave_rendering() override { rendering_ = false; }
    void clear_stencil(const Rect& area) override;
    void set_viewport(float x, float y, float w, float h, float zmin, float zmax) override {
        const D3D12_VIEWPORT v{x, y, w, h, zmin, zmax};
        l_->RSSetViewports(1, &v);
    }
    void set_scissor(Rect r) override {
        const D3D12_RECT s{r.x, r.y, r.x + static_cast<LONG>(r.w), r.y + static_cast<LONG>(r.h)};
        if (have_sc_ && std::memcmp(&s, &last_sc_, sizeof s) == 0) return;
        l_->RSSetScissorRects(1, &s);
        have_sc_ = true, last_sc_ = s;
    }
    bool draw(const PipeKey& k, const Bindings& b, std::uint32_t first, std::uint32_t count) override {
        return draw_instanced(k, b, nullptr, first, count, 0, 0, 1);
    }
    bool draw_indexed(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase) override {
        return ib != nullptr && draw_instanced(k, b, ib, first, count, vbase, 0, 1);
    }
    bool draw_instanced(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                        std::uint32_t first_inst, std::uint32_t ninst) override;
    bool draw_indirect(const PipeKey& k, const Bindings& b, const Buffer* cmds, std::uint64_t off, std::uint32_t n) override;

private:
    struct Part {  // (of a slot's ring)
        Buf* b = nullptr;
        std::uint64_t off = 0;
        std::uint8_t* ptr() const { return b->ptr + off; }
        D3D12_GPU_VIRTUAL_ADDRESS va() const { return b->va + off; }
    };
    struct Slot {
        ID3D12CommandAllocator* alloc[2] = {};
        ID3D12GraphicsCommandList* list[2] = {};  // (the slot's, its prologue's)
        bool pre_used = false, external = false, submitted = false;
        std::uint64_t value = 0;
        std::vector<Buf*> ring;
        std::size_t ring_i = 0;
        std::uint64_t ring_used = 0;
        std::uint32_t views = 0;
        std::vector<std::pair<std::uint64_t, Part>> inline_ids;
        ID3D12QueryHeap* queries = nullptr;
        Buf* times = nullptr;
        struct Pass {
            int lane;
            const char* name;
        };
        std::array<Pass, kPasses> passes{};
        int npass = 0;
        bool pass_open = false;
        double submit_ms = 0;
    };
    struct Module {
        ShaderStage stage = ShaderStage::Vertex;
        const void* code = nullptr;
        std::uint32_t size = 0, uavs = 0;
        ID3D12PipelineState* compute = nullptr;
    };
    struct Pipe {
        ID3D12PipelineState* pso = nullptr;
        std::uint32_t root = 0;
    };

    Slot& slot() { return slots_[static_cast<std::size_t>(slot_i_)]; }
    Part room(std::uint64_t bytes, std::uint64_t align);
    void to(Img& im, D3D12_RESOURCE_STATES s);
    void transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to, UINT sub = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);
    void use(const Buffer* b, D3D12_RESOURCE_STATES s);
    int view(ID3D12Resource* r, DXGI_FORMAT f, D3D12_SRV_DIMENSION dim, std::uint32_t layers, std::uint32_t mip, std::uint32_t mips, int at);
    int rtv(Img& im, std::uint32_t mip);
    int dsv(Img& im, std::uint32_t layer);
    bool sub_alloc(const D3D12_RESOURCE_ALLOCATION_INFO& ai, Img& im);
    ID3D12RootSignature* root(std::uint32_t key);
    const Module* module(ShaderId id, ShaderStage want) const;
    const Pipe* graphics(const PipeKey& k, bool indirect);
    bool make_blits(std::string& error);
    void blit(Img& src, std::uint32_t smip, const float uv[4], Img& dst, std::uint32_t dmip, Rect d, bool linear);
    void copy_in(Img& t, UINT sub, Rect r, const Buffer* src, std::uint64_t off);
    void ready_defaults();
    bool bind(bool gfx, ID3D12PipelineState* pso, std::uint32_t root_key, const Bindings& b, const Img* dst = nullptr);
    Img* target_copy(const Bindings& b);
    bool before_draw(const PipeKey& k, const Bindings& b, bool indirect);
    void base(std::uint32_t vertex, std::uint32_t instance) {
        if (last_base_[0] == vertex && last_base_[1] == instance) return;
        const std::uint32_t v[2] = {vertex, instance};
        l_->SetGraphicsRoot32BitConstants(kBase, 2, v, 0);
        last_base_ = {vertex, instance};
    }
    void report_times(Slot& s);
    void said(const char* what, HRESULT hr);
    void forget_state();
    void set_heaps() {
        ID3D12DescriptorHeap* h[] = {views_.heap, samplers_.heap};
        l_->SetDescriptorHeaps(2, h);
    }

    GpuContext c_;
    ID3D12Device* dev_;
    Caps caps_;
    ID3D12Fence* fence_ = nullptr;
    std::uint64_t fence_next_ = 1;
    std::atomic<int> submitting_{0};  // (threads waiting for the queue to submit a slot)
    Heap views_, targets_, depths_, samplers_;
    std::uint32_t slot_views0_ = 0;
    std::vector<Slot> slots_;
    int slot_i_ = 0;
    ID3D12GraphicsCommandList* l_ = nullptr;
    std::uint64_t list_id_[3] = {1, 1, 1};  // (Buf::Use::list: the lists being recorded)
    const void* external_ = nullptr;        // (the caller's list that list_id_[2] is)
    std::uint64_t list_next_ = 2;
    int list_i_ = 0;
    std::unordered_map<ShaderId, Module> modules_;
    std::unordered_map<Key, Pipe, KeyHash> pipes_;
    std::unordered_map<std::uint32_t, ID3D12RootSignature*> roots_;
    std::vector<VertexLayout> layouts_;
    ID3D12RootSignature* blit_root_ = nullptr;
    std::unordered_map<int, ID3D12PipelineState*> blit_psos_;  // (by the format drawn into)
    ID3D12CommandSignature* indirect_ = nullptr;
    struct SubBlock {
        ID3D12Heap* heap;
        std::uint64_t used;
    };
    std::vector<SubBlock> sub_blocks_;
    std::unordered_map<std::uint32_t, std::vector<std::pair<ID3D12Heap*, std::uint64_t>>> sub_free_;
    GpuTimeFn time_fn_ = nullptr;
    void* time_user_ = nullptr;
    double tick_ms_ = 0;
    // the rendering
    bool rendering_ = false;
    DXGI_FORMAT rt_color_ = DXGI_FORMAT_UNKNOWN, rt_depth_ = DXGI_FORMAT_UNKNOWN;
    D3D12_CPU_DESCRIPTOR_HANDLE rt_dsv_{};
    Img* rt_ = nullptr;  // (its target; null in a joined or a depth one)
    struct Copy {        // (target_copy: one for each kind and size of target)
        Img* im;
        std::uint64_t used;
    };
    std::vector<Copy> copies_;
    std::uint64_t starts_ = 0;  // (slots begun)
    // what the list has bound (graphics)
    ID3D12PipelineState* last_pso_ = nullptr;
    std::uint32_t last_root_ = ~0u;
    std::array<D3D12_GPU_VIRTUAL_ADDRESS, kBuffers + 1> last_va_{};
    std::array<int, kTables> last_tab_{};
    std::array<std::uint8_t, kPushBytes> last_push_{};
    std::uint32_t last_push_n_ = 0;
    std::array<std::uint32_t, 2> last_base_{~0u, ~0u};
    int last_topo_ = -1, last_ref_ = -1;
    bool have_bc_ = false, have_sc_ = false;
    float last_bc_ = 0;
    D3D12_RECT last_sc_{};
    std::array<D3D12_VERTEX_BUFFER_VIEW, 2> last_vb_{};
    std::uint32_t last_vn_ = 0;
    const Buffer* last_ib_ = nullptr;
    Buf* dummy_ = nullptr;
    Img *white_ = nullptr, *blank_ = nullptr, *far_ = nullptr;
    bool defaults_ready_ = false;
    std::atomic<bool> told_{false};
};

void D3d12GpuDevice::said(const char* what, HRESULT hr) {
    if (told_.exchange(true)) return;
    std::fprintf(stderr, "[gpu-d3d12] %s failed (0x%08lx; the device: 0x%08lx)\n", what, static_cast<unsigned long>(hr),
                 static_cast<unsigned long>(dev_->GetDeviceRemovedReason()));
}

D3d12GpuDevice::~D3d12GpuDevice() {
#ifdef RAC_TEXTURE_PACKS
    rac::packs::clear_query(dev_);
#endif
    if (fence_ != nullptr && c_.queue_mutex != nullptr) wait_idle();
    destroy(dummy_);
    destroy(white_);
    destroy(blank_);
    for (const Copy& c : copies_) destroy(c.im);
    destroy(far_);
    for (Slot& s : slots_) {
        for (int i = 0; i < 2; ++i) drop(s.list[i]), drop(s.alloc[i]);
        for (Buf* b : s.ring) destroy(b);
        destroy(s.times);
        drop(s.queries);
    }
    for (auto& [k, p] : pipes_) drop(p.pso);
    for (auto& [id, m] : modules_) drop(m.compute);
    for (auto& [f, p] : blit_psos_) drop(p);
    for (auto& [k, r] : roots_) drop(r);
    drop(blit_root_);
    drop(indirect_);
    for (SubBlock& b : sub_blocks_) drop(b.heap);
    for (Heap* h : {&views_, &targets_, &depths_, &samplers_}) drop(h->heap);
    drop(fence_);
    dev_->Release();
}

bool D3d12GpuDevice::init(const ShaderTable& shaders, int slots, std::string& error) {
    if (slots < 1 || slots > kMaxSlots || c_.queue_mutex == nullptr || c_.queue == nullptr) {
        error = "init: 1 .. kMaxSlots slots, a queue and its mutex wanted";
        return false;
    }
    if (const char* miss = gpu_device_missing(dev_)) {
        error = std::string("this device has no ") + miss;
        return false;
    }
    caps_.indexed = caps_.instanced = caps_.indirect = caps_.compute = caps_.prologue = true;
#ifdef RAC_TEXTURE_PACKS
    rac::packs::use_dx_memory(dev_);
#endif
    caps_.color_formats = caps_.stencil = caps_.shadow_maps = true;
    caps_.dst_read = caps_.dst_read_copies = true;
    caps_.max_image = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    std::uint64_t hz = 0;
    caps_.timestamps = SUCCEEDED(c_.queue->GetTimestampFrequency(&hz)) && hz != 0;
    if (hz != 0) tick_ms_ = 1000.0 / static_cast<double>(hz);

    if (FAILED(dev_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_))) ||
        !views_.init(dev_, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kViews, true) || !targets_.init(dev_, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kTargets, false) ||
        !depths_.init(dev_, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kDepths, false) || !samplers_.init(dev_, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplers, true)) {
        error = "the fence or the descriptor heaps could not be made";
        return false;
    }
    views_.cap = slot_views0_ = kViews - kMaxSlots * kSlotViews;  // (the images' part)
    for (unsigned i = 0; i < kSamplers; ++i) {
        D3D12_SAMPLER_DESC d{};
        const bool lin = (i & 1u) != 0, mip = (i & 2u) != 0, cmp = (i & 32u) != 0;
        int f = (lin ? 0x14 : 0) | (mip ? 1 : 0);  // (D3D12_FILTER's bits: min 0x10, mag 0x4, mip 0x1)
        if ((i & 16u) != 0 && lin) f = 0x55;        // (ANISOTROPIC)
        d.Filter = static_cast<D3D12_FILTER>(f | (cmp ? 0x80 : 0));
        d.AddressU = (i & 4u) != 0 ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        d.AddressV = (i & 8u) != 0 ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        d.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        d.MaxAnisotropy = 16;
        d.ComparisonFunc = cmp ? D3D12_COMPARISON_FUNC_LESS_EQUAL : D3D12_COMPARISON_FUNC_NEVER;
        d.MaxLOD = D3D12_FLOAT32_MAX;
        dev_->CreateSampler(&d, samplers_.cpu(static_cast<int>(i)));
    }
    layouts_.assign(shaders.layouts, shaders.layouts + shaders.layout_count);
    for (std::uint32_t i = 0; i < shaders.count; ++i) {
        const ShaderBlob& sb = shaders.blobs[i];
        Module m;
        m.stage = sb.stage;
        std::uint32_t magic = 0;
        if (sb.size >= 4) std::memcpy(&magic, sb.code, 4);
        if (magic == 0x43425844u) {  // ("DXBC": DXIL's container)
            m.code = sb.code, m.size = static_cast<std::uint32_t>(sb.size);
        } else if (const GpuShader* g = find_gpu_shader(sb.code, sb.size)) {
            m.code = g->dxil, m.size = g->size, m.uavs = g->uavs;
        }  // (else none: said when a pipeline wants it -- a shader that reads its target has none)
        if (!modules_.emplace(sb.id, m).second) {
            error = "shader " + std::to_string(sb.id) + ": twice in the table";
            return false;
        }
    }
    if (!make_blits(error)) return false;
    D3D12_INDIRECT_ARGUMENT_DESC arg{};
    arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
    D3D12_COMMAND_SIGNATURE_DESC cs{};
    cs.ByteStride = sizeof(D3D12_DRAW_ARGUMENTS);
    cs.NumArgumentDescs = 1;
    cs.pArgumentDescs = &arg;
    if (FAILED(dev_->CreateCommandSignature(&cs, nullptr, IID_PPV_ARGS(&indirect_)))) caps_.indirect = false;

    slots_.resize(static_cast<std::size_t>(slots));
    for (Slot& s : slots_) {
        bool ok = true;
        for (int i = 0; i < 2 && ok; ++i)
            ok = SUCCEEDED(dev_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s.alloc[i]))) &&
                 SUCCEEDED(dev_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.alloc[i], nullptr, IID_PPV_ARGS(&s.list[i]))) &&
                 SUCCEEDED(s.list[i]->Close());
        if (ok && caps_.timestamps) {
            D3D12_QUERY_HEAP_DESC q{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * kPasses, 0};
            s.times = static_cast<Buf*>(make_buffer(BufferKind::Readback, 2 * kPasses * 8));
            ok = SUCCEEDED(dev_->CreateQueryHeap(&q, IID_PPV_ARGS(&s.queries))) && s.times != nullptr;
        }
        if (!ok) {
            error = "the slots' objects could not be made";
            return false;
        }
    }
    dummy_ = static_cast<Buf*>(make_buffer(BufferKind::Storage, 4096));
    white_ = static_cast<Img*>(make_image(ImageKind::Texture, 1, 1, 1, 1));
    blank_ = static_cast<Img*>(make_image(ImageKind::Picture, 1, 1, 1, 1));
    far_ = static_cast<Img*>(make_image(ImageKind::DepthLayers, 1, 1, 1, 1));
    if (dummy_ == nullptr || white_ == nullptr || blank_ == nullptr || far_ == nullptr) {
        error = "the default binding objects could not be made";
        return false;
    }
    return true;
}

// ---- resources ----

Buffer* D3d12GpuDevice::make_buffer(BufferKind kind, std::uint64_t size) {
    auto b = std::make_unique<Buf>();
    b->kind = kind;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_CUSTOM;
    hp.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
    hp.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
    const D3D12_RESOURCE_DESC d = buffer_desc((std::max<std::uint64_t>(size, 1) + 255) & ~std::uint64_t{255}, true);
    if (FAILED(dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&b->r)))) return nullptr;
    void* p = nullptr;
    if (FAILED(b->r->Map(0, nullptr, &p))) {
        drop(b->r);
        return nullptr;
    }
    b->ptr = static_cast<std::uint8_t*>(p);
    b->size = size;
    b->va = b->r->GetGPUVirtualAddress();
    return b.release();
}

void D3d12GpuDevice::destroy(Buffer* mb) {
    if (mb == nullptr) return;
    auto* b = static_cast<Buf*>(mb);
    if (last_ib_ == mb) last_ib_ = nullptr;
    drop(b->r);
    delete b;
}

// (a view in the shader-visible heap: at `at`, or a place of its own)
int D3d12GpuDevice::view(ID3D12Resource* r, DXGI_FORMAT f, D3D12_SRV_DIMENSION dim, std::uint32_t layers, std::uint32_t mip, std::uint32_t mips, int at) {
    if (at < 0) at = views_.alloc();
    if (at < 0) {
        std::fprintf(stderr, "[gpu-d3d12] out of image views\n");
        return -1;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC d{};
    d.Format = f;
    d.ViewDimension = dim;
    d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    if (dim == D3D12_SRV_DIMENSION_TEXTURE2DARRAY) {
        d.Texture2DArray.MostDetailedMip = mip;
        d.Texture2DArray.MipLevels = mips;
        d.Texture2DArray.ArraySize = layers;
    } else {
        d.Texture2D.MostDetailedMip = mip;
        d.Texture2D.MipLevels = mips;
    }
    dev_->CreateShaderResourceView(r, &d, views_.cpu(at));
    return at;
}

// The textures' memory in shared blocks, as gpu_vk_device.cpp's sub_alloc: a GS level makes and frees thousands of small ones
bool D3d12GpuDevice::sub_alloc(const D3D12_RESOURCE_ALLOCATION_INFO& ai, Img& im) {
    std::uint64_t size = 4096;
    std::uint32_t cls = 12;
    while (size < ai.SizeInBytes || size < ai.Alignment) size <<= 1, ++cls;
    if (size > kSubMax) return false;
    im.sub_key = cls;
    if (auto& fl = sub_free_[cls]; !fl.empty()) {
        im.sub_heap = fl.back().first, im.sub_off = fl.back().second;
        fl.pop_back();
        return true;
    }
    if (sub_blocks_.empty() || ((sub_blocks_.back().used + size - 1) & ~(size - 1)) + size > kSubBlock) {
        D3D12_HEAP_DESC h{};
        h.SizeInBytes = kSubBlock;
        h.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
        h.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
        SubBlock nb{};
        if (FAILED(dev_->CreateHeap(&h, IID_PPV_ARGS(&nb.heap)))) return false;
        sub_blocks_.push_back(nb);
    }
    SubBlock& b = sub_blocks_.back();
    im.sub_heap = b.heap;
    im.sub_off = (b.used + size - 1) & ~(size - 1);
    b.used = im.sub_off + size;
    return true;
}

Image* D3d12GpuDevice::make_image(ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) {
    auto im = std::make_unique<Img>();
    im->kind = kind;
    im->w = w;
    im->h = h;
    const bool layered = kind == ImageKind::Texture || kind == ImageKind::DepthLayers;
    im->layers = layered ? std::max(1u, layers) : 1;
    im->mips = kind == ImageKind::Texture || color_kind(kind) ? std::max(1u, mips) : 1;
    im->depth = kind == ImageKind::Depth || kind == ImageKind::DepthLayers || kind == ImageKind::DepthStencil;
    im->fmt = kind == ImageKind::DepthStencil ? DXGI_FORMAT_D32_FLOAT_S8X24_UINT : im->depth ? DXGI_FORMAT_D32_FLOAT : color_format(kind);
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = static_cast<UINT16>(im->layers);
    d.MipLevels = static_cast<UINT16>(im->mips);
    d.Format = typeless(im->fmt);
    d.SampleDesc.Count = 1;
    d.Flags = im->depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : kind == ImageKind::Texture ? D3D12_RESOURCE_FLAG_NONE : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    HRESULT hr = E_FAIL;
    if (kind == ImageKind::Texture) {
        d.Alignment = D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT;  // (refused for a large one: its size then says so)
        D3D12_RESOURCE_ALLOCATION_INFO ai = dev_->GetResourceAllocationInfo(0, 1, &d);
        if (ai.SizeInBytes == UINT64_MAX || ai.Alignment != D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT) {
            d.Alignment = 0;
            ai = dev_->GetResourceAllocationInfo(0, 1, &d);
        }
        if (sub_alloc(ai, *im)) hr = dev_->CreatePlacedResource(im->sub_heap, im->sub_off, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&im->r));
        d.Alignment = 0;
    }
    if (FAILED(hr)) {
        if (im->sub_heap != nullptr) sub_free_[im->sub_key].push_back({im->sub_heap, im->sub_off});
        im->sub_heap = nullptr;
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        hr = dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&im->r));
    }
    if (FAILED(hr)) {
        std::fprintf(stderr, "[gpu-d3d12] an image of %u x %u could not be made (0x%08lx)\n", w, h, static_cast<unsigned long>(hr));
        return nullptr;
    }
    im->srv = view(im->r, sampled(im->fmt), layered ? D3D12_SRV_DIMENSION_TEXTURE2DARRAY : D3D12_SRV_DIMENSION_TEXTURE2D, im->layers, 0, im->mips, -1);
    const bool two = kind == ImageKind::Texture && im->layers == 1;
    if (two) im->srv2d = view(im->r, sampled(im->fmt), D3D12_SRV_DIMENSION_TEXTURE2D, 1, 0, im->mips, -1);
    if (im->srv < 0 || (two && im->srv2d < 0)) {
        destroy(im.release());
        return nullptr;
    }
    return im.release();
}

Image* D3d12GpuDevice::wrap_image(ImageKind kind, std::uint32_t w, std::uint32_t h, const void* native) {
    if (kind == ImageKind::DepthStencil || native == nullptr) return nullptr;
    const auto& si = *static_cast<const GpuSharedImage*>(native);
    if (si.image == nullptr) return nullptr;
    const D3D12_RESOURCE_DESC d = si.image->GetDesc();
    auto im = std::make_unique<Img>();
    im->kind = kind;
    im->w = w;
    im->h = h;
    im->layers = d.DepthOrArraySize;
    im->mips = d.MipLevels;
    im->depth = kind == ImageKind::Depth || kind == ImageKind::DepthLayers;
    im->fmt = im->depth ? DXGI_FORMAT_D32_FLOAT : d.Format;
    im->r = si.image;
    im->r->AddRef();
    im->own = kPictureState;
    if (si.state != nullptr) im->state = si.state;
    im->wrapped = true;
    const bool layered = kind == ImageKind::Texture || kind == ImageKind::DepthLayers;
    im->srv = view(im->r, sampled(im->fmt), layered ? D3D12_SRV_DIMENSION_TEXTURE2DARRAY : D3D12_SRV_DIMENSION_TEXTURE2D, im->layers, 0, im->mips, -1);
    if (im->srv < 0) {
        destroy(im.release());
        return nullptr;
    }
    return im.release();
}

void D3d12GpuDevice::destroy(Image* mi) {
    if (mi == nullptr) return;
    Img* im = img(mi);
    views_.give(im->srv);
    views_.give(im->srv2d);
    for (int i : im->rtv) targets_.give(i);
    for (int i : im->dsv) depths_.give(i);
    drop(im->r);
    if (im->sub_heap != nullptr) sub_free_[im->sub_key].push_back({im->sub_heap, im->sub_off});
    delete im;
}

int D3d12GpuDevice::rtv(Img& im, std::uint32_t mip) {
    if (im.rtv.size() < im.mips) im.rtv.resize(im.mips, -1);
    int& i = im.rtv[mip];
    if (i >= 0) return i;
    if ((i = targets_.alloc()) < 0) return -1;
    D3D12_RENDER_TARGET_VIEW_DESC d{};
    d.Format = im.fmt;
    d.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    d.Texture2D.MipSlice = mip;
    dev_->CreateRenderTargetView(im.r, &d, targets_.cpu(i));
    return i;
}
int D3d12GpuDevice::dsv(Img& im, std::uint32_t layer) {
    if (im.dsv.size() < im.layers) im.dsv.resize(im.layers, -1);
    int& i = im.dsv[layer];
    if (i >= 0) return i;
    if ((i = depths_.alloc()) < 0) return -1;
    D3D12_DEPTH_STENCIL_VIEW_DESC d{};
    d.Format = im.fmt;
    d.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
    d.Texture2DArray.FirstArraySlice = layer;
    d.Texture2DArray.ArraySize = 1;
    dev_->CreateDepthStencilView(im.r, &d, depths_.cpu(i));
    return i;
}

// ---- states ----

void D3d12GpuDevice::transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to_state, UINT sub) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.StateBefore = from;
    b.Transition.StateAfter = to_state;
    b.Transition.Subresource = sub;
    l_->ResourceBarrier(1, &b);
}
void D3d12GpuDevice::to(Img& im, D3D12_RESOURCE_STATES s) {
    const auto now = static_cast<D3D12_RESOURCE_STATES>(*im.state);
    if (now == s) return;
    transition(im.r, now, s);
    *im.state = s;
}

// A buffer's next use in this list. From COMMON the first reading or writing needs no barrier, nor another reading after a
// reading that needed none (Direct3D 12's promotion); the rest do
void D3d12GpuDevice::use(const Buffer* mb, D3D12_RESOURCE_STATES s) {
    auto& b = *const_cast<Buf*>(buf(mb));
    Buf::Use& u = b.use[list_i_];
    const auto kWrites = D3D12_RESOURCE_STATE_UNORDERED_ACCESS | D3D12_RESOURCE_STATE_COPY_DEST;
    if (u.list != list_id_[list_i_]) {
        u = {list_id_[list_i_], s, false};
        return;
    }
    if ((u.state & s) == s) return;
    if ((u.state & kWrites) == 0 && (s & kWrites) == 0) {
        const auto both = u.state | s;
        if (u.fixed) transition(b.r, u.state, both);
        u.state = both;
        return;
    }
    transition(b.r, u.state, s);
    u.state = s, u.fixed = true;
}

// ---- slots ----

void D3d12GpuDevice::forget_state() {
    last_pso_ = nullptr, last_root_ = ~0u, last_push_n_ = 0, last_topo_ = last_ref_ = -1, have_bc_ = have_sc_ = false;
    last_vn_ = 0, last_ib_ = nullptr;
}

// `bytes` of the slot's memory, until it comes round again
D3d12GpuDevice::Part D3d12GpuDevice::room(std::uint64_t bytes, std::uint64_t align) {
    Slot& s = slot();
    for (;;) {
        if (s.ring_i == s.ring.size()) {
            Buffer* b = make_buffer(BufferKind::Staging, std::max(kChunk, bytes));
            if (b == nullptr) {
                said("a slot's memory", E_OUTOFMEMORY);
                return {};
            }
            s.ring.push_back(static_cast<Buf*>(b));
        }
        Buf* b = s.ring[s.ring_i];
        const std::uint64_t at = (s.ring_used + align - 1) & ~(align - 1);
        if (at + bytes <= b->size) {
            s.ring_used = at + bytes;
            return {b, at};
        }
        ++s.ring_i;
        s.ring_used = 0;
    }
}

void D3d12GpuDevice::wait_slot(int i) {
    Slot& s = slots_[static_cast<std::size_t>(i)];
    if (!s.submitted) return;
    s.submitted = false;
    if (fence_->GetCompletedValue() < s.value) fence_->SetEventOnCompletion(s.value, nullptr);  // (no event: it returns once done)
    if (const HRESULT hr = dev_->GetDeviceRemovedReason(); FAILED(hr)) {  // (a lost device's fence is done at once)
        said("a frame's commands", hr);
        s.npass = 0;
        return;
    }
    report_times(s);
}

void D3d12GpuDevice::report_times(Slot& s) {
    const int n = s.npass;
    s.npass = 0;
    if (n == 0 || time_fn_ == nullptr) return;
    std::array<std::uint64_t, 2 * kPasses> t{};
    std::memcpy(t.data(), s.times->ptr, sizeof(std::uint64_t) * 2 * static_cast<std::size_t>(n));
    for (std::size_t i = 0; i < static_cast<std::size_t>(n); ++i)
        time_fn_(time_user_, s.passes[i].lane, s.passes[i].name, static_cast<double>(t[2 * i]) * tick_ms_, static_cast<double>(t[2 * i + 1]) * tick_ms_, s.submit_ms);
}

void D3d12GpuDevice::pass_begin(int lane, const char* name) {
    if (!caps_.timestamps || l_ == nullptr) return;
    Slot& s = slot();
    if (l_ != s.list[0]) return;
    if (s.pass_open) pass_end();
    if (s.npass == kPasses) return;
    s.passes[static_cast<std::size_t>(s.npass)] = {lane, name};
    l_->EndQuery(s.queries, D3D12_QUERY_TYPE_TIMESTAMP, static_cast<UINT>(2 * s.npass));
    s.pass_open = true;
}
void D3d12GpuDevice::pass_end() {
    if (l_ == nullptr) return;
    Slot& s = slot();
    if (!s.pass_open || l_ != s.list[0]) return;
    l_->EndQuery(s.queries, D3D12_QUERY_TYPE_TIMESTAMP, static_cast<UINT>(2 * s.npass + 1));
    ++s.npass;
    s.pass_open = false;
}

void D3d12GpuDevice::ready_defaults() {
    if (defaults_ready_) return;
    defaults_ready_ = true;
    std::memset(dummy_->ptr, 0xff, 4);
    upload_image(white_, 0, 0, dummy_, 0);
    to(*white_, kRead);
    const float black[4] = {0, 0, 0, 1};
    clear_image(blank_, black);
    to(*blank_, kRead);
    clear_depth(far_, 1.0f);
    to(*far_, kRead);
}

void D3d12GpuDevice::begin_slot(int i) {
    wait_slot(i);
    slot_i_ = i;
    ++starts_;
    std::erase_if(copies_, [&](const Copy& c) {  // (long out of use, so long out of every slot)
        if (starts_ - c.used < 64 + slots_.size()) return false;
        destroy(c.im);
        return true;
    });
    Slot& s = slot();
    s.alloc[0]->Reset();
    s.list[0]->Reset(s.alloc[0], nullptr);
    s.pre_used = s.external = s.pass_open = false;
    s.npass = 0;
    s.ring_i = 0, s.ring_used = 0, s.views = 0;
    s.inline_ids.clear();
    l_ = s.list[0];
    list_i_ = 0;
    list_id_[0] = list_next_++;
    list_id_[1] = list_next_++;
    forget_state();
    set_heaps();
    ready_defaults();
}

bool D3d12GpuDevice::begin_prologue() {
    Slot& s = slot();
    if (s.external || l_ != s.list[0]) return false;
    l_ = s.list[1];
    if (!s.pre_used) {
        s.alloc[1]->Reset();
        l_->Reset(s.alloc[1], nullptr);
        set_heaps();
        s.pre_used = true;
    }
    list_i_ = 1;
    forget_state();
    return true;
}
void D3d12GpuDevice::end_prologue() {
    Slot& s = slot();
    if (l_ != s.list[1]) return;
    l_ = s.list[0];
    list_i_ = 0;
    forget_state();
}

std::uint64_t D3d12GpuDevice::submit_slot(int i) {
    Slot& s = slots_[static_cast<std::size_t>(i)];
    if (s.pass_open) pass_end();
    if (s.npass != 0) {
        use(s.times, D3D12_RESOURCE_STATE_COPY_DEST);
        l_->ResolveQueryData(s.queries, D3D12_QUERY_TYPE_TIMESTAMP, 0, static_cast<UINT>(2 * s.npass), s.times->r, 0);
    }
    HRESULT hr = s.list[0]->Close();
    if (s.pre_used && SUCCEEDED(hr)) hr = s.list[1]->Close();
    l_ = nullptr;
    const auto t0 = std::chrono::steady_clock::now();
    ++submitting_;
    std::lock_guard<std::mutex> lock(*c_.queue_mutex);
    if (--submitting_ == 0) submitting_.notify_all();
    const auto t1 = std::chrono::steady_clock::now();
    s.submit_ms = std::chrono::duration<double, std::milli>(t1.time_since_epoch()).count();
    if (SUCCEEDED(hr)) {
        // (two calls: the buffers the prologue wrote fall back to COMMON between them)
        ID3D12CommandList* pre = s.list[1];
        ID3D12CommandList* cmd = s.list[0];
        if (s.pre_used) c_.queue->ExecuteCommandLists(1, &pre);
        c_.queue->ExecuteCommandLists(1, &cmd);
        s.value = fence_next_++;
        hr = c_.queue->Signal(fence_, s.value);
        s.submitted = SUCCEEDED(hr);
    }
    if (FAILED(hr)) {
        s.npass = 0;
        said("a slot's submit", hr);
    }
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
}

// (the queue is free while this waits: another thread's slots go on, and this waits for none of theirs submitted since. A
// mutex is not fair: a thread that waits here again and again would keep a submit out for seconds, so submits go first. The queue is
// the game's too, so what else it was given is not known here: the fence is signalled every time)
void D3d12GpuDevice::wait_idle() {
    std::uint64_t v = 0;
    for (int n; (n = submitting_) != 0;) submitting_.wait(n);
    {
        std::lock_guard<std::mutex> lock(*c_.queue_mutex);
        v = fence_next_++;
        if (FAILED(c_.queue->Signal(fence_, v))) return;
    }
    if (fence_->GetCompletedValue() < v) fence_->SetEventOnCompletion(v, nullptr);
}

// (the caller's list: this device's descriptor heaps and root signature are on it from here, the caller sets its own again after)
void D3d12GpuDevice::begin_external(const void* cmd, int i, bool fresh) {
    slot_i_ = i;
    Slot& s = slot();
    if (fresh) {
        s.ring_i = 0, s.ring_used = 0, s.views = 0;
        s.inline_ids.clear();
    }
    s.external = true;
    l_ = static_cast<ID3D12GraphicsCommandList*>(const_cast<void*>(cmd));
    list_i_ = 2;
    if (fresh || cmd != external_) list_id_[2] = list_next_++;  // (else the same list goes on: its buffers are as it left them)
    external_ = cmd;
    forget_state();
    set_heaps();
    ready_defaults();
}

// ---- transfers ----

namespace {
D3D12_TEXTURE_COPY_LOCATION sub_of(ID3D12Resource* r, UINT sub) {
    D3D12_TEXTURE_COPY_LOCATION l{};
    l.pResource = r;
    l.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    l.SubresourceIndex = sub;
    return l;
}
D3D12_TEXTURE_COPY_LOCATION rows_of(ID3D12Resource* r, std::uint64_t off, DXGI_FORMAT f, UINT w, UINT h, UINT pitch) {
    D3D12_TEXTURE_COPY_LOCATION l{};
    l.pResource = r;
    l.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    l.PlacedFootprint.Offset = off;
    l.PlacedFootprint.Footprint = {f, w, h, 1, pitch};
    return l;
}
constexpr std::uint32_t padded(std::uint32_t row) { return (row + 255u) & ~255u; }
}  // namespace

// `r` of a level's rows, one after the other at `off` in `src`: from where they are when Direct3D 12 takes them there (rows of a
// multiple of 256 bytes, at a multiple of 512), else moved into the slot's memory now -- so the CPU writes `src` before this call
void D3d12GpuDevice::copy_in(Img& t, UINT sub, Rect r, const Buffer* src, std::uint64_t off) {
    const std::uint32_t row = r.w * format_bytes(t.fmt), pitch = padded(row);
    const std::uint64_t n = std::uint64_t{row} * r.h;
    if (off > src->size || n > src->size - off) {
        std::fprintf(stderr, "[gpu-d3d12] an upload past the end of its buffer\n");
        return;
    }
    ID3D12Resource* from = buf(src)->r;
    if (row == pitch && (off & 511) == 0) {
        use(src, D3D12_RESOURCE_STATE_COPY_SOURCE);
    } else {
        const Part p = room(std::uint64_t{pitch} * r.h, 512);
        if (p.b == nullptr) return;
        for (std::uint32_t y = 0; y < r.h; ++y) std::memcpy(p.ptr() + std::uint64_t{y} * pitch, src->ptr + off + std::uint64_t{y} * row, row);
        use(p.b, D3D12_RESOURCE_STATE_COPY_SOURCE);
        from = p.b->r, off = p.off;
    }
    to(t, D3D12_RESOURCE_STATE_COPY_DEST);
    const auto d = sub_of(t.r, sub);
    const auto s = rows_of(from, off, t.depth ? DXGI_FORMAT_R32_FLOAT : t.fmt, r.w, r.h, pitch);
    l_->CopyTextureRegion(&d, static_cast<UINT>(r.x), static_cast<UINT>(r.y), 0, &s, nullptr);
}
void D3d12GpuDevice::upload_image(Image* mt, std::uint32_t layer, std::uint32_t mip, const Buffer* src, std::uint64_t off) {
    Img& t = *img(mt);
    copy_in(t, mip + layer * t.mips, {0, 0, std::max(1u, t.w >> mip), std::max(1u, t.h >> mip)}, src, off);
}
void D3d12GpuDevice::upload_rect(Image* mt, Rect r, const Buffer* src, std::uint64_t off) {
    if (r.w != 0 && r.h != 0) copy_in(*img(mt), 0, r, src, off);
}

void D3d12GpuDevice::clear_image(Image* mi, const float rgba[4]) {
    Img& im = *img(mi);
    if (im.depth) return clear_depth(mi, rgba[0]);
    if (im.kind != ImageKind::Texture) {
        to(im, D3D12_RESOURCE_STATE_RENDER_TARGET);
        for (std::uint32_t m = 0; m < im.mips; ++m)
            if (const int v = rtv(im, m); v >= 0) l_->ClearRenderTargetView(targets_.cpu(v), rgba, 0, nullptr);
        return;
    }
    // (a Texture is no render target: its pixels written)
    std::uint8_t c[4];
    for (int i = 0; i < 4; ++i) c[i] = static_cast<std::uint8_t>(std::clamp(rgba[i], 0.0f, 1.0f) * 255.0f + 0.5f);
    const Part p = room(std::uint64_t{padded(im.w * 4)} * im.h, 512);
    if (p.b == nullptr) return;
    for (std::uint64_t i = 0; i < std::uint64_t{padded(im.w * 4)} * im.h; i += 4) std::memcpy(p.ptr() + i, c, 4);
    use(p.b, D3D12_RESOURCE_STATE_COPY_SOURCE);
    to(im, D3D12_RESOURCE_STATE_COPY_DEST);
    for (std::uint32_t l = 0; l < im.layers; ++l)
        for (std::uint32_t m = 0; m < im.mips; ++m) {
            const UINT w = std::max(1u, im.w >> m), h = std::max(1u, im.h >> m);
            const auto d = sub_of(im.r, m + l * im.mips);
            const auto s = rows_of(p.b->r, p.off, im.fmt, w, h, padded(w * 4));
            l_->CopyTextureRegion(&d, 0, 0, 0, &s, nullptr);
        }
}

void D3d12GpuDevice::clear_depth(Image* mi, float value) {
    Img& im = *img(mi);
    to(im, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    const auto flags = im.kind == ImageKind::DepthStencil ? D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL : D3D12_CLEAR_FLAG_DEPTH;
    for (std::uint32_t i = 0; i < im.layers; ++i)
        if (const int v = dsv(im, i); v >= 0) l_->ClearDepthStencilView(depths_.cpu(v), flags, value, 0, 0, nullptr);
}

void D3d12GpuDevice::copy_regions(Image* ms, Image* md, const CopyRegion* r, std::uint32_t n) {
    if (n == 0) return;
    Img &src = *img(ms), &dst = *img(md);
    if (&src == &dst || src.depth != dst.depth) {
        std::fprintf(stderr, "[gpu-d3d12] copy_regions: two images, both colours or both depths, wanted\n");
        return;
    }
    for (std::uint32_t i = 0; i < n; ++i) {
        const CopyRegion& c = r[i];
        if (c.w == 0 || c.h == 0) continue;
        const bool whole = c.sx == 0 && c.sy == 0 && c.dx == 0 && c.dy == 0 && c.w == src.w && c.h == src.h && src.w == dst.w && src.h == dst.h;
        if (src.depth && !whole) {  // (Direct3D 12 copies depths whole: a part is drawn, texel for texel)
            blit_image(ms, {c.sx, c.sy, c.w, c.h}, md, {c.dx, c.dy, c.w, c.h}, false);
            continue;
        }
        to(src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        to(dst, D3D12_RESOURCE_STATE_COPY_DEST);
        const auto d = sub_of(dst.r, 0), s = sub_of(src.r, 0);
        const D3D12_BOX box{static_cast<UINT>(c.sx), static_cast<UINT>(c.sy), 0, static_cast<UINT>(c.sx) + c.w, static_cast<UINT>(c.sy) + c.h, 1};
        l_->CopyTextureRegion(&d, static_cast<UINT>(c.dx), static_cast<UINT>(c.dy), 0, &s, whole ? nullptr : &box);
    }
}

bool D3d12GpuDevice::make_blits(std::string& error) {
    if (g_blit[0].dxil == nullptr) {
        error = "built without its Direct3D 12 shaders";
        return false;
    }
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER p[2]{};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[0].Constants.Num32BitValues = 5;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[1].DescriptorTable = {1, &range};
    D3D12_STATIC_SAMPLER_DESC s[2]{};
    for (UINT i = 0; i < 2; ++i) {
        s[i].Filter = i == 0 ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        s[i].AddressU = s[i].AddressV = s[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s[i].MaxLOD = D3D12_FLOAT32_MAX;
        s[i].ShaderRegister = i;
    }
    const D3D12_ROOT_SIGNATURE_DESC d{2, p, 2, s, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *sig = nullptr, *err = nullptr;
    const bool ok = SUCCEEDED(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)) &&
                    SUCCEEDED(dev_->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&blit_root_)));
    drop(sig);
    drop(err);
    if (!ok) error = "the blits' root signature could not be made";
    return ok;
}

// `src`'s level `smip`, uv[0..1] its corner and uv[2..3] the opposite one, drawn over `d` of `dst`'s level `dmip`; `src` readable by
// shaders and `dst` a target already
void D3d12GpuDevice::blit(Img& src, std::uint32_t smip, const float uv[4], Img& dst, std::uint32_t dmip, Rect d, bool linear) {
    ID3D12PipelineState*& pso = blit_psos_[static_cast<int>(dst.fmt)];
    if (pso == nullptr) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
        p.pRootSignature = blit_root_;
        p.VS = {g_blit[0].dxil, g_blit[0].size};
        const GpuShader& ps = g_blit[dst.depth ? 2 : 1];
        p.PS = {ps.dxil, ps.size};
        p.BlendState.RenderTarget[0].RenderTargetWriteMask = 0xf;
        p.SampleMask = UINT_MAX;
        p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        p.RasterizerState.DepthClipEnable = TRUE;
        p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        p.SampleDesc.Count = 1;
        if (dst.depth) {
            p.DepthStencilState.DepthEnable = TRUE;
            p.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            p.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            p.DSVFormat = dst.fmt;
        } else {
            p.NumRenderTargets = 1;
            p.RTVFormats[0] = dst.fmt;
        }
        if (const HRESULT hr = dev_->CreateGraphicsPipelineState(&p, IID_PPV_ARGS(&pso)); FAILED(hr)) {
            pso = nullptr;
            return said("a blit's pipeline", hr);
        }
    }
    Slot& s = slot();
    if (s.views == kSlotViews) {
        std::fprintf(stderr, "[gpu-d3d12] more than %u blits in a slot: one left out\n", kSlotViews);
        return;
    }
    const int v = static_cast<int>(slot_views0_ + static_cast<std::uint32_t>(slot_i_) * kSlotViews + s.views++);
    view(src.r, sampled(src.fmt), D3D12_SRV_DIMENSION_TEXTURE2D, 1, smip, 1, v);
    const int at = dst.depth ? dsv(dst, 0) : rtv(dst, dmip);
    if (at < 0) return;
    const D3D12_CPU_DESCRIPTOR_HANDLE h = dst.depth ? depths_.cpu(at) : targets_.cpu(at);
    l_->OMSetRenderTargets(dst.depth ? 0 : 1, dst.depth ? nullptr : &h, FALSE, dst.depth ? &h : nullptr);
    const D3D12_VIEWPORT vp{static_cast<float>(d.x), static_cast<float>(d.y), static_cast<float>(d.w), static_cast<float>(d.h), 0, 1};
    const D3D12_RECT sc{d.x, d.y, d.x + static_cast<LONG>(d.w), d.y + static_cast<LONG>(d.h)};
    l_->RSSetViewports(1, &vp);
    l_->RSSetScissorRects(1, &sc);
    l_->SetGraphicsRootSignature(blit_root_);
    l_->SetPipelineState(pso);
    l_->SetGraphicsRoot32BitConstants(0, 4, uv, 0);
    l_->SetGraphicsRoot32BitConstant(0, linear ? 1 : 0, 4);
    l_->SetGraphicsRootDescriptorTable(1, views_.gpu(v));
    l_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    l_->DrawInstanced(4, 1, 0, 0);
    forget_state();
}

void D3d12GpuDevice::blit_image(Image* ms, Rect s, Image* md, Rect d, bool linear) {
    if (s.w == 0 || s.h == 0 || d.w == 0 || d.h == 0) return;
    Img &src = *img(ms), &dst = *img(md);
    if (&src == &dst || dst.kind == ImageKind::Texture || src.depth != dst.depth) {
        std::fprintf(stderr, "[gpu-d3d12] blit_image: two images, the second drawn into, wanted\n");
        return;
    }
    to(src, kRead);
    to(dst, dst.depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float w = static_cast<float>(src.w), h = static_cast<float>(src.h);
    const float uv[4] = {static_cast<float>(s.x) / w, static_cast<float>(s.y) / h, static_cast<float>(s.x + static_cast<std::int32_t>(s.w)) / w,
                         static_cast<float>(s.y + static_cast<std::int32_t>(s.h)) / h};
    blit(src, 0, uv, dst, 0, d, linear && !src.depth);
}

void D3d12GpuDevice::make_mips(Image* mi) {
    Img& im = *img(mi);
    if (rendering_ || im.depth || im.kind == ImageKind::Texture) {
        std::fprintf(stderr, "[gpu-d3d12] make_mips: a colour image, outside a rendering\n");
        return;
    }
    to(im, kRead);
    const float all[4] = {0, 0, 1, 1};
    for (std::uint32_t m = 1; m < im.mips; ++m) {
        transition(im.r, kRead, D3D12_RESOURCE_STATE_RENDER_TARGET, m);
        blit(im, m - 1, all, im, m, {0, 0, std::max(1u, im.w >> m), std::max(1u, im.h >> m)}, true);
        transition(im.r, D3D12_RESOURCE_STATE_RENDER_TARGET, kRead, m);
    }
}

void D3d12GpuDevice::read_rect(Image* mi, Rect r, Buffer* mdst, std::uint64_t off) {
    if (r.w == 0 || r.h == 0) return;
    Img& im = *img(mi);
    const std::uint32_t row = r.w * format_bytes(im.fmt);
    if (off > mdst->size || std::uint64_t{row} * r.h > mdst->size - off) {
        std::fprintf(stderr, "[gpu-d3d12] a read past the end of its buffer\n");
        return;
    }
    const auto back = static_cast<D3D12_RESOURCE_STATES>(*im.state);
    to(im, D3D12_RESOURCE_STATE_COPY_SOURCE);
    // (a depth image is copied whole, then its part taken)
    const Rect c = im.depth ? Rect{0, 0, im.w, im.h} : r;
    const std::uint32_t pitch = padded(c.w * format_bytes(im.fmt));
    const bool direct = !im.depth && row == pitch && (off & 511) == 0;
    Part p{static_cast<Buf*>(mdst), off};
    if (!direct) p = room(std::uint64_t{pitch} * c.h, 512);
    if (p.b == nullptr) return;
    use(p.b, D3D12_RESOURCE_STATE_COPY_DEST);
    const auto d = rows_of(p.b->r, p.off, im.depth ? DXGI_FORMAT_R32_FLOAT : im.fmt, c.w, c.h, pitch);
    const auto s = sub_of(im.r, 0);
    const D3D12_BOX box{static_cast<UINT>(r.x), static_cast<UINT>(r.y), 0, static_cast<UINT>(r.x) + r.w, static_cast<UINT>(r.y) + r.h, 1};
    l_->CopyTextureRegion(&d, 0, 0, 0, &s, im.depth ? nullptr : &box);
    if (!direct) {  // (the rows put together by the GPU too: there whoever waited for the list, and however)
        std::uint64_t from = p.off;
        if (im.depth) from += std::uint64_t{pitch} * static_cast<std::uint32_t>(r.y) + 4u * static_cast<std::uint32_t>(r.x);
        use(p.b, D3D12_RESOURCE_STATE_COPY_SOURCE);
        use(mdst, D3D12_RESOURCE_STATE_COPY_DEST);
        const auto rows = [&](std::uint32_t y, std::uint64_t n) { l_->CopyBufferRegion(buf(mdst)->r, off + std::uint64_t{y} * row, p.b->r, from + std::uint64_t{y} * pitch, n); };
        if (row == pitch) rows(0, std::uint64_t{row} * r.h);
        else for (std::uint32_t y = 0; y < r.h; ++y) rows(y, row);
    }
    if (back != D3D12_RESOURCE_STATE_COMMON) to(im, back);
}

// ---- pipelines ----

ID3D12RootSignature* D3d12GpuDevice::root(std::uint32_t key) {
    ID3D12RootSignature*& rs = roots_[key];
    if (rs != nullptr) return rs;
    D3D12_ROOT_PARAMETER p[kRoots]{};
    p[kPush].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[kPush].Constants = {0, kPushSpace, kPushBytes / 4};
    if ((key & kIndirectBase) != 0) {
        p[kBase].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        p[kBase].Descriptor = {1, kPushSpace};
    } else {
        p[kBase].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        p[kBase].Constants = {1, kPushSpace, 2};
    }
    for (UINT i = 0; i < kBuffers; ++i) {
        p[kBuffer0 + i].ParameterType = (key >> i & 1u) != 0 ? D3D12_ROOT_PARAMETER_TYPE_UAV : D3D12_ROOT_PARAMETER_TYPE_SRV;
        p[kBuffer0 + i].Descriptor = {i, 0};
    }
    p[kInline].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    p[kInline].Descriptor = {kInlineReg, 0};
    constexpr UINT kRegs[3] = {kTextureReg, kFrameReg, kFrame1Reg};
    D3D12_DESCRIPTOR_RANGE r[kTables]{};
    for (UINT i = 0; i < kTables; ++i) {
        const bool dst = kTex + i == kDst;
        r[i] = {i < 3 || dst ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV : D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, dst ? 0 : kRegs[i % 3], dst ? 1u : 0u, 0};
        p[kTex + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        p[kTex + i].DescriptorTable = {1, &r[i]};
    }
    const D3D12_ROOT_SIGNATURE_DESC d{kRoots, p, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    ID3DBlob *sig = nullptr, *err = nullptr;
    HRESULT hr = D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (SUCCEEDED(hr)) hr = dev_->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&rs));
    if (FAILED(hr)) said("a root signature", hr);
    drop(sig);
    drop(err);
    return rs;
}

const D3d12GpuDevice::Module* D3d12GpuDevice::module(ShaderId id, ShaderStage want) const {
    const auto it = modules_.find(id);
    if (it == modules_.end() || it->second.stage != want || it->second.code == nullptr) {
        std::fprintf(stderr, "[gpu-d3d12] shader %u: %s\n", static_cast<unsigned>(id),
                     it == modules_.end() || it->second.stage != want ? "not in the table, or not that stage" : "no DXIL made for it when the game was built");
        return nullptr;
    }
    return &it->second;
}

const D3d12GpuDevice::Pipe* D3d12GpuDevice::graphics(const PipeKey& k, bool indirect) {
    Key key{k, rt_color_, rt_depth_, indirect ? kIndirectBase : 0};
    key.k.pad[0] = 0;
    if (const auto it = pipes_.find(key); it != pipes_.end()) return &it->second;
    Pipe& out = pipes_.emplace(key, Pipe{}).first->second;
    const Module *vs = module(k.vs, ShaderStage::Vertex), *fs = module(k.fs, ShaderStage::Fragment);
    if (vs == nullptr || fs == nullptr || k.vertex_layout > layouts_.size() || k.provoking_last) {
        std::fprintf(stderr, "[gpu-d3d12] a pipeline this device cannot make (shaders %u, %u)\n", static_cast<unsigned>(k.vs), static_cast<unsigned>(k.fs));
        return &out;
    }
    out.root = (vs->uavs | fs->uavs) | key.root;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
    p.pRootSignature = root(out.root);
    p.VS = {vs->code, vs->size};
    p.PS = {fs->code, fs->size};
    std::array<D3D12_INPUT_ELEMENT_DESC, kVertexAttrs> el{};
    if (k.vertex_layout != 0) {
        static constexpr DXGI_FORMAT kFmt[] = {DXGI_FORMAT_R32_FLOAT,      DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32B32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT,
                                               DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R32_UINT,     DXGI_FORMAT_R32G32_UINT,     DXGI_FORMAT_R32G32B32A32_UINT};
        const VertexLayout& L = layouts_[k.vertex_layout - 1u];
        const std::uint32_t n = std::min<std::uint32_t>(L.count, kVertexAttrs);
        for (std::uint32_t i = 0; i < n; ++i) {
            const VertexAttr& a = L.attrs[i];
            const bool second = L.stride1 != 0 && a.stream == 1, inst = second && L.instance1 != 0;
            el[i] = {"TEXCOORD", a.location, kFmt[static_cast<std::size_t>(a.format) & 7u], second ? 1u : 0u, a.offset,
                     inst ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, inst ? 1u : 0u};
        }
        p.InputLayout = {el.data(), n};
    }
    static constexpr D3D12_PRIMITIVE_TOPOLOGY_TYPE kTopo[] = {D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                                              D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE, D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT};
    p.PrimitiveTopologyType = kTopo[k.topology & 3u];
    auto& rs = p.RasterizerState;
    rs.FillMode = D3D12_FILL_MODE_SOLID;
    rs.CullMode = k.cull == 1 ? D3D12_CULL_MODE_BACK : k.cull == 2 ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_NONE;
    rs.FrontCounterClockwise = TRUE;
    rs.DepthClipEnable = TRUE;
    if (k.bias != 0) rs.DepthBias = 2, rs.SlopeScaledDepthBias = 1.5f;
    auto& ds = p.DepthStencilState;
    if (rt_depth_ != DXGI_FORMAT_UNKNOWN) {
        // (Vulkan writes no depth without its test; the test that always passes is Direct3D's way to write alone)
        ds.DepthEnable = k.depth_test != 0;
        ds.DepthWriteMask = k.depth_test != 0 && k.depth_write != 0 ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        ds.DepthFunc = k.depth_test != 0 ? static_cast<D3D12_COMPARISON_FUNC>(k.depth_test) : D3D12_COMPARISON_FUNC_ALWAYS;
    }
    if (k.stencil != kStencilOff) {
        const bool inside = k.stencil == kStencilInside;
        D3D12_DEPTH_STENCILOP_DESC so{};
        so.StencilFailOp = so.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
        so.StencilPassOp = inside                         ? D3D12_STENCIL_OP_KEEP
                           : k.stencil == kStencilMark ? D3D12_STENCIL_OP_REPLACE
                           : k.stencil == kStencilUp   ? D3D12_STENCIL_OP_INCR
                                                       : D3D12_STENCIL_OP_DECR;
        so.StencilFunc = inside ? D3D12_COMPARISON_FUNC_LESS : D3D12_COMPARISON_FUNC_ALWAYS;
        ds.StencilEnable = TRUE;
        ds.StencilReadMask = 0xff;
        ds.StencilWriteMask = inside ? 0 : 0xff;
        ds.FrontFace = ds.BackFace = so;
    }
    auto& bl = p.BlendState.RenderTarget[0];
    bl.BlendEnable = k.blend != 0;
    bl.SrcBlend = blend_factor(k.src, false);
    bl.DestBlend = blend_factor(k.dst, false);
    bl.BlendOp = blend_op(k.blend_op);
    bl.SrcBlendAlpha = blend_factor(k.src_a, true);
    bl.DestBlendAlpha = blend_factor(k.dst_a, true);
    bl.BlendOpAlpha = blend_op(k.alpha_op != 0 ? static_cast<std::uint8_t>(k.alpha_op - 1) : k.blend_op);
    bl.RenderTargetWriteMask = k.write_mask & 0xfu;
    p.SampleMask = UINT_MAX;
    p.SampleDesc.Count = 1;
    if (rt_color_ != DXGI_FORMAT_UNKNOWN) p.NumRenderTargets = 1, p.RTVFormats[0] = rt_color_;
    p.DSVFormat = rt_depth_;
    if (const HRESULT hr = dev_->CreateGraphicsPipelineState(&p, IID_PPV_ARGS(&out.pso)); FAILED(hr)) {
        std::fprintf(stderr, "[gpu-d3d12] a pipeline of shaders %u, %u failed (0x%08lx)\n", static_cast<unsigned>(k.vs), static_cast<unsigned>(k.fs),
                     static_cast<unsigned long>(hr));
        out.pso = nullptr;
    }
    return &out;
}

// ---- binding, drawing ----

bool D3d12GpuDevice::bind(bool gfx, ID3D12PipelineState* pso, std::uint32_t root_key, const Bindings& b, const Img* dst) {
    if (pso == nullptr) return false;
    Img* tex = b.texture != nullptr ? img(b.texture) : white_;
    Img* fr = b.frame != nullptr ? img(b.frame) : blank_;
    Img* fr1 = b.frame1 != nullptr ? img(b.frame1) : b.frame1_sampler.compare ? far_ : blank_;
    if (tex->kind != ImageKind::Texture || (fr->kind == ImageKind::Texture && fr->srv2d < 0) || (fr1->kind == ImageKind::Texture && fr1->srv2d < 0)) {
        std::fprintf(stderr, "[gpu-d3d12] Bindings: the texture must be a Texture, a frame a Target, Picture, Depth, Color* or one-layer Texture\n");
        return false;
    }
    if (b.sampler.compare || b.frame_sampler.compare || fr->kind == ImageKind::DepthLayers ||
        (fr1->kind == ImageKind::DepthLayers) != (b.frame1_sampler.compare != 0)) {
        std::fprintf(stderr, "[gpu-d3d12] Bindings: a DepthLayers is frame1's, with Sampler::compare\n");
        return false;
    }
    for (Img* im : {tex, fr, fr1})
        if (*im->state != kPictureState) {
            if (rendering_) {  // (as Vulkan's: sample() before the rendering)
                std::fprintf(stderr, "[gpu-d3d12] an image sampled inside a rendering without sample() before it\n");
                return false;
            }
            to(*im, kRead);
        }
    D3D12_GPU_VIRTUAL_ADDRESS inl = dummy_->va;
    if (b.inline_size != 0) {
        Slot& s = slot();
        Part p;
        if (b.inline_id != 0)
            for (const auto& [id, at] : s.inline_ids)
                if (id == b.inline_id) p = at;
        if (p.b == nullptr) {
            if (b.inline_size > kInlineBytes || b.inline_data == nullptr) return false;
            p = room(kInlineBytes, 256);
            if (p.b == nullptr) return false;
            std::memcpy(p.ptr(), b.inline_data, b.inline_size);
            if (b.inline_id != 0) s.inline_ids.emplace_back(b.inline_id, p);
        }
        use(p.b, kRead);  // (found again too: what else is in its buffer may have been copied to since)
        inl = p.va();
    }
    ID3D12RootSignature* rs = root(root_key);
    if (rs == nullptr) return false;
    const bool fresh = !gfx || root_key != last_root_;
    if (fresh) gfx ? l_->SetGraphicsRootSignature(rs) : l_->SetComputeRootSignature(rs);
    if (!gfx || pso != last_pso_) l_->SetPipelineState(pso);
    last_pso_ = gfx ? pso : nullptr;
    for (std::uint32_t i = 0; i <= kBuffers; ++i) {
        D3D12_GPU_VIRTUAL_ADDRESS va = inl;
        const bool uav = i < kBuffers && (root_key >> i & 1u) != 0;
        if (i < kBuffers) {
            const Buf* bb = b.buffers[i] != nullptr ? buf(b.buffers[i]) : dummy_;
            va = bb->va + (b.buffers[i] != nullptr ? b.offsets[i] : 0);
            if (b.buffers[i] != nullptr) use(bb, uav ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : kRead);
        }
        if (!fresh && va == last_va_[i]) continue;
        last_va_[i] = va;
        const UINT at = kBuffer0 + i;
        if (uav)
            gfx ? l_->SetGraphicsRootUnorderedAccessView(at, va) : l_->SetComputeRootUnorderedAccessView(at, va);
        else
            gfx ? l_->SetGraphicsRootShaderResourceView(at, va) : l_->SetComputeRootShaderResourceView(at, va);
    }
    const std::array<int, kTables> tab = {tex->srv, fr->kind == ImageKind::Texture ? fr->srv2d : fr->srv, fr1->kind == ImageKind::Texture ? fr1->srv2d : fr1->srv,
                                    static_cast<int>(sampler_bits(b.sampler)), static_cast<int>(sampler_bits(b.frame_sampler)),
                                    static_cast<int>(sampler_bits(b.frame1_sampler)), (dst != nullptr ? dst : blank_)->srv};
    for (UINT i = 0; i < kTables; ++i) {
        if (!fresh && tab[i] == last_tab_[i]) continue;
        const D3D12_GPU_DESCRIPTOR_HANDLE h = (i < 3 || kTex + i == kDst ? views_ : samplers_).gpu(tab[i]);
        gfx ? l_->SetGraphicsRootDescriptorTable(kTex + i, h) : l_->SetComputeRootDescriptorTable(kTex + i, h);
    }
    last_tab_ = tab;
    const std::uint32_t pn = std::min(b.push_size, kPushBytes);
    if (pn != 0 && (fresh || pn != last_push_n_ || std::memcmp(b.push, last_push_.data(), pn) != 0)) {
        gfx ? l_->SetGraphicsRoot32BitConstants(kPush, (pn + 3) / 4, b.push, 0) : l_->SetComputeRoot32BitConstants(kPush, (pn + 3) / 4, b.push, 0);
        std::memcpy(last_push_.data(), b.push, pn);
        last_push_n_ = pn;
    }
    if (fresh) last_base_ = {~0u, ~0u};
    last_root_ = gfx ? root_key : ~0u;
    return true;
}

void D3d12GpuDevice::dispatch(ShaderId cs, const Bindings& b, std::uint32_t gx, std::uint32_t gy, std::uint32_t gz) {
    const Module* found = module(cs, ShaderStage::Compute);
    if (found == nullptr) return;
    Module& m = modules_.at(cs);
    if (m.compute == nullptr) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC p{};
        p.pRootSignature = root(m.uavs);
        p.CS = {m.code, m.size};
        if (const HRESULT hr = dev_->CreateComputePipelineState(&p, IID_PPV_ARGS(&m.compute)); FAILED(hr)) {
            m.compute = nullptr;
            return said("a compute pipeline", hr);
        }
    }
    if (!bind(false, m.compute, m.uavs, b)) return;
    // (two dispatches with no barrier between them may run together, as on Vulkan)
    l_->Dispatch(gx, gy, gz);
}

void D3d12GpuDevice::barrier_compute_to_draw() {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;  // (a buffer read as anything else gets its transition when it is bound)
    l_->ResourceBarrier(1, &b);
}

void D3d12GpuDevice::begin_rendering(Image* mt, Image* md, const float* clear_rgba, const float* clear_depth_to) {
    Img& t = *img(mt);
    to(t, D3D12_RESOURCE_STATE_RENDER_TARGET);
    rt_color_ = t.fmt;
    rt_ = &t;
    rt_depth_ = DXGI_FORMAT_UNKNOWN;
    const D3D12_CPU_DESCRIPTOR_HANDLE rh = targets_.cpu(std::max(0, rtv(t, 0)));
    if (md != nullptr) {
        Img& d = *img(md);
        to(d, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        rt_depth_ = d.fmt;
        rt_dsv_ = depths_.cpu(std::max(0, dsv(d, 0)));
        if (clear_depth_to != nullptr) l_->ClearDepthStencilView(rt_dsv_, D3D12_CLEAR_FLAG_DEPTH, *clear_depth_to, 0, 0, nullptr);
    }
    l_->OMSetRenderTargets(1, &rh, FALSE, md != nullptr ? &rt_dsv_ : nullptr);
    if (clear_rgba != nullptr) l_->ClearRenderTargetView(rh, clear_rgba, 0, nullptr);
    rendering_ = true;
    set_viewport(0.0f, 0.0f, static_cast<float>(t.w), static_cast<float>(t.h), 0.0f, 1.0f);
    set_scissor({0, 0, t.w, t.h});
}

bool D3d12GpuDevice::begin_depth(Image* map, std::uint32_t layer, const float* clear) {
    if (map == nullptr || (map->kind != ImageKind::DepthLayers && map->kind != ImageKind::Depth) || layer >= map->layers) return false;
    Img& d = *img(map);
    const int v = d.wrapped ? -1 : dsv(d, layer);
    if (v < 0) return false;
    to(d, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    rt_color_ = DXGI_FORMAT_UNKNOWN;
    rt_ = nullptr;
    rt_depth_ = d.fmt;
    rt_dsv_ = depths_.cpu(v);
    l_->OMSetRenderTargets(0, nullptr, FALSE, &rt_dsv_);
    if (clear != nullptr) l_->ClearDepthStencilView(rt_dsv_, D3D12_CLEAR_FLAG_DEPTH, *clear, 0, 0, nullptr);
    rendering_ = true;
    set_viewport(0.0f, 0.0f, static_cast<float>(d.w), static_cast<float>(d.h), 0.0f, 1.0f);
    set_scissor({0, 0, d.w, d.h});
    return true;
}

// (DXGI_FORMATs; the stencil's is its depth's. clear_stencil needs the caller's view: not in a joined rendering)
bool D3d12GpuDevice::join_rendering(std::uint32_t colour, std::uint32_t depth, std::uint32_t) {
    rt_color_ = static_cast<DXGI_FORMAT>(colour);
    rt_depth_ = static_cast<DXGI_FORMAT>(depth);
    rt_dsv_ = {};
    rt_ = nullptr;
    rendering_ = true;
    return true;
}

void D3d12GpuDevice::clear_stencil(const Rect& a) {
    if (!rendering_ || rt_depth_ != DXGI_FORMAT_D32_FLOAT_S8X24_UINT || rt_dsv_.ptr == 0) return;
    const D3D12_RECT r{a.x, a.y, a.x + static_cast<LONG>(a.w), a.y + static_cast<LONG>(a.h)};
    l_->ClearDepthStencilView(rt_dsv_, D3D12_CLEAR_FLAG_STENCIL, 0, static_cast<UINT8>(kStencilStart), 1, &r);
}

// Direct3D 12 has no reading of the pixel being drawn over: the draw reads a copy of the target made just before it, only where the
// draw can reach (the scissor, and the caller's Bindings::reach). What earlier draws wrote is in it, as after Vulkan's barrier
Img* D3d12GpuDevice::target_copy(const Bindings& b) {
    if (rt_ == nullptr) return nullptr;
    Img& t = *rt_;
    auto it = std::find_if(copies_.begin(), copies_.end(), [&](const Copy& c) { return c.im->kind == t.kind && c.im->fmt == t.fmt && c.im->w == t.w && c.im->h == t.h; });
    if (it == copies_.end()) {
        Img* im = static_cast<Img*>(make_image(t.kind, t.w, t.h, 1, 1));
        if (im == nullptr) return nullptr;
        it = copies_.insert(it, {im, 0});
    }
    it->used = starts_;
    Img& c = *it->im;
    LONG x0 = std::max<LONG>(0, last_sc_.left), y0 = std::max<LONG>(0, last_sc_.top);
    LONG x1 = std::min<LONG>(static_cast<LONG>(t.w), last_sc_.right), y1 = std::min<LONG>(static_cast<LONG>(t.h), last_sc_.bottom);
    if (b.reach.w != 0) {
        x0 = std::max<LONG>(x0, b.reach.x), x1 = std::min<LONG>(x1, b.reach.x + static_cast<LONG>(b.reach.w));
        y0 = std::max<LONG>(y0, b.reach.y), y1 = std::min<LONG>(y1, b.reach.y + static_cast<LONG>(b.reach.h));
    }
    if (x0 < x1 && y0 < y1) {
        to(t, D3D12_RESOURCE_STATE_COPY_SOURCE);
        to(c, D3D12_RESOURCE_STATE_COPY_DEST);
        const auto d = sub_of(c.r, 0), s = sub_of(t.r, 0);
        const D3D12_BOX box{static_cast<UINT>(x0), static_cast<UINT>(y0), 0, static_cast<UINT>(x1), static_cast<UINT>(y1), 1};
        l_->CopyTextureRegion(&d, box.left, box.top, 0, &s, &box);
        to(t, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    to(c, kRead);
    return &c;
}

bool D3d12GpuDevice::before_draw(const PipeKey& k, const Bindings& b, bool indirect) {
    if (k.stencil != kStencilOff && rt_depth_ != DXGI_FORMAT_D32_FLOAT_S8X24_UINT) return false;
    const Pipe* p = graphics(k, indirect);
    if (p->pso == nullptr) return false;
    const Img* dst = nullptr;
    if (k.reads_target && (dst = target_copy(b)) == nullptr) return false;
    if (!bind(true, p->pso, p->root, b, dst)) return false;
    if (k.vertex_layout != 0) {
        const VertexLayout& L = layouts_[k.vertex_layout - 1u];
        const bool two = L.stride1 != 0;
        if (b.vertices == nullptr || (two && b.vertices1 == nullptr)) return false;
        std::array<D3D12_VERTEX_BUFFER_VIEW, 2> vb{};
        const auto put = [&](std::size_t i, const Buffer* from, std::uint64_t off, UINT stride) {
            off = std::min(off, from->size);
            vb[i] = {buf(from)->va + off, static_cast<UINT>(std::min<std::uint64_t>(from->size - off, UINT_MAX)), stride};
            use(from, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        };
        put(0, b.vertices, b.vertex_offset, L.stride);
        if (two) put(1, b.vertices1, b.vertex_offset1, L.stride1);
        const std::uint32_t n = two ? 2 : 1;
        if (n != last_vn_ || std::memcmp(vb.data(), last_vb_.data(), n * sizeof vb[0]) != 0) {
            l_->IASetVertexBuffers(0, n, vb.data());
            last_vn_ = n, last_vb_ = vb;
        }
    }
    static constexpr D3D_PRIMITIVE_TOPOLOGY kTopo[] = {D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP, D3D_PRIMITIVE_TOPOLOGY_LINELIST,
                                                       D3D_PRIMITIVE_TOPOLOGY_POINTLIST};
    if (last_topo_ != k.topology) l_->IASetPrimitiveTopology(kTopo[k.topology & 3u]), last_topo_ = k.topology;
    if (k.stencil != kStencilOff) {
        const int ref = static_cast<int>(k.stencil == kStencilMark ? kStencilStart + 1 : kStencilStart);
        if (ref != last_ref_) l_->OMSetStencilRef(static_cast<UINT>(ref)), last_ref_ = ref;
    }
    if (!have_bc_ || b.blend_const != last_bc_) {
        const float c[4] = {b.blend_const, b.blend_const, b.blend_const, b.blend_const};
        l_->OMSetBlendFactor(c);
        have_bc_ = true, last_bc_ = b.blend_const;
    }
    return true;
}

namespace {
// A draw past the end of its index buffer is refused: a Radeon RX 5000 can hang on one (index_range.h)
bool in_indices(const Buffer* ib, std::uint32_t first, std::uint32_t count) {
    if (index_range_ok(first, count, ib->size / 4)) return true;
    static std::atomic<std::uint32_t> shown{0};
    if (shown.fetch_add(1, std::memory_order_relaxed) < 8)
        std::fprintf(stderr, "[gpu] indexed draw refused: first %u count %u of %llu indices\n", first, count, static_cast<unsigned long long>(ib->size / 4));
    return false;
}
}  // namespace

bool D3d12GpuDevice::draw_instanced(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                                    std::uint32_t first_inst, std::uint32_t ninst) {
    if ((ib != nullptr && !in_indices(ib, first, count)) || !before_draw(k, b, false)) return false;
    base(ib != nullptr ? static_cast<std::uint32_t>(vbase) : first, first_inst);
    if (ib == nullptr) {
        l_->DrawInstanced(count, ninst, first, first_inst);
        return true;
    }
    use(ib, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    if (ib != last_ib_) {
        const D3D12_INDEX_BUFFER_VIEW v{buf(ib)->va, static_cast<UINT>(std::min<std::uint64_t>(ib->size, UINT_MAX)), DXGI_FORMAT_R32_UINT};
        l_->IASetIndexBuffer(&v);
        last_ib_ = ib;
    }
    l_->DrawIndexedInstanced(count, ninst, first, vbase, first_inst);
    return true;
}

// Each command's first vertex and instance (the GPU may have written them) copied to where the shader reads its base from, then
// the draw from the command as it is: Vulkan's four words are Direct3D 12's
bool D3d12GpuDevice::draw_indirect(const PipeKey& k, const Bindings& b, const Buffer* cmds, std::uint64_t off, std::uint32_t n) {
    if (!caps_.indirect || cmds == nullptr || off > cmds->size || std::uint64_t{n} * sizeof(D3D12_DRAW_ARGUMENTS) > cmds->size - off) return false;
    if (n == 0) return true;
    const Part p = room(std::uint64_t{n} * 256, 256);
    if (p.b == nullptr) return false;
    use(cmds, D3D12_RESOURCE_STATE_COPY_SOURCE);
    use(p.b, D3D12_RESOURCE_STATE_COPY_DEST);
    for (std::uint32_t i = 0; i < n; ++i)
        l_->CopyBufferRegion(p.b->r, p.off + std::uint64_t{i} * 256, buf(cmds)->r, off + std::uint64_t{i} * sizeof(D3D12_DRAW_ARGUMENTS) + 8, 8);
    use(p.b, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    use(cmds, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    if (!before_draw(k, b, true)) return false;
    for (std::uint32_t i = 0; i < n; ++i) {
        l_->SetGraphicsRootConstantBufferView(kBase, p.va() + std::uint64_t{i} * 256);
        l_->ExecuteIndirect(indirect_, 1, buf(cmds)->r, off + std::uint64_t{i} * sizeof(D3D12_DRAW_ARGUMENTS), nullptr, 0);
    }
    return true;
}

}  // namespace

// ---- the shaders' table ----

std::uint64_t spirv_hash(const void* spirv, std::uint64_t bytes) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    const auto* p = static_cast<const std::uint8_t*>(spirv);
    for (std::uint64_t i = 0; i + 4 <= bytes; i += 4) {
        std::uint32_t w;
        std::memcpy(&w, p + i, 4);
        h = (h ^ w) * 0x100000001b3ull;
    }
    return h;
}
void add_gpu_shaders(const GpuShader* shaders, std::uint32_t n) { table().insert(table().end(), shaders, shaders + n); }
void set_gpu_util_shaders(const GpuShader (&blit)[3]) { std::copy(std::begin(blit), std::end(blit), std::begin(g_blit)); }
const GpuShader* find_gpu_shader(const void* spirv, std::uint64_t bytes) {
    const std::uint64_t h = spirv_hash(spirv, bytes);
    for (const GpuShader& s : table())
        if (s.spirv == h) return &s;
    return nullptr;
}

const char* gpu_device_missing(ID3D12Device* device) {
    if (device == nullptr) return "Direct3D 12";
    constexpr auto k66 = static_cast<D3D_SHADER_MODEL>(0x66);  // (D3D_SHADER_MODEL_6_6: MinGW 13's header stops before it)
    D3D12_FEATURE_DATA_SHADER_MODEL sm{k66};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof sm)) || sm.HighestShaderModel < k66) return "shader model 6.6";
    D3D12_FEATURE_DATA_D3D12_OPTIONS o{};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof o)) || o.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_2)
        return "resource binding tier 2";
    return nullptr;
}

std::unique_ptr<rac::gpu::Device> create_gpu_device(const GpuContext& c) {
    if (c.device == nullptr) return nullptr;
    return std::make_unique<D3d12GpuDevice>(c);
}

}  // namespace rac::d3d12
