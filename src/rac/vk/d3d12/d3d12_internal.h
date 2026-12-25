// The Direct3D 12 renderer's internals (docs/d3d12.md): shared by rac/vk/d3d12/*.cpp, nothing outside them.
//
// The renderer's Vulkan code runs on Direct3D 12 through this layer, as it runs on Metal through a game's RAC_GAME_VK_APPLE_SOURCES:
// the rac::vk API (rac/vk/vk_context.h, in rac::vk::d3d12, forwarded to by rac/vk/vk_dispatch.cpp) and the Vulkan
// commands the rendering modules record (volk's function pointers, pointed here at Direct3D 12 versions).
//
// Vulkan's handles stand for the layer's objects:
// - VkBuffer, VkImage: a Res (an ID3D12Resource and the state of each of its subresources); VkImageView: a View;
// - VkSampler: a Sampler; VkShaderModule: a ShaderInfo (the shader's DXIL, its resources); VkPipeline: a Pipe;
// - VkDescriptorSetLayout, VkDescriptorSet, VkDescriptorPool, VkPipelineLayout, VkQueryPool, VkAccelerationStructureKHR:
//   SetLayout, DescSet, DescPool, PipeLayout, QueryPool, Accel;
// - VkCommandBuffer: a token for the list it records into (the frame's, or the upload batch's); VkDevice and the rest: tokens.
//
// The layer tracks each resource's state itself and puts the barriers in before each use: the modules' image layouts and
// pipeline barriers are kept, not used (a pipeline barrier is a UAV barrier). The descriptors are made at each draw from what
// the bound sets hold, into a ring of the shader-visible heap. Every destroy is deferred until the GPU is past the work recorded
// so far (a fence value): nothing is freed under a command list being recorded or run (cb8735e's lesson).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

// (this layer's own API: rac::vk's functions declared in rac::vk::d3d12 alone, so that argument-dependent lookup on rac::vk's
// types finds no other backend's: vk_context.h, RAC_VK_BACKEND_NS)
#define RAC_VK_BACKEND_NS d3d12
#include <rac/vk/vk_context.h>
#include <rac/vk/d3d12/d3d12_host.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace rac::d3d12 {

using vk::GpuBuffer;
using vk::GpuImage;
using vk::RenderTarget;
using vk::kFramesInFlight;

// ---- resources ----
struct Res {
    ID3D12Resource* r = nullptr;
    bool buffer = true;
    bool cpu = false;          // (a buffer in system memory, mapped)
    bool fixed = false;        // (its state never changes: an acceleration structure's storage)
    uint64_t size = 0;         // (a buffer's)
    void* mapped = nullptr;
    uint64_t va = 0;           // (a buffer's GPU address)
    // an image's
    VkFormat vkfmt = VK_FORMAT_UNDEFINED;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;  // (the resource's: typeless for a depth format)
    uint32_t w = 0, h = 0, layers = 1, mips = 1, planes = 1;
    bool depth = false, stencil = false;
    std::vector<D3D12_RESOURCE_STATES> st;  // (per subresource; a buffer's one)
    bool uniform = true;  // (every subresource in st[0]'s state; the others' entries not kept up to date)
    const char* use = "";
    uint32_t sub_count() const { return mips * layers * planes; }
    uint32_t sub(uint32_t mip, uint32_t layer, uint32_t plane) const { return mip + layer * mips + plane * mips * layers; }
};

struct View {
    Res* res = nullptr;
    VkImageViewType type = VK_IMAGE_VIEW_TYPE_2D;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t base_mip = 0, mips = 1, base_layer = 0, layers = 1;
    int rtv = -1, dsv = -1;  // (its render target / depth view in the CPU heaps, made when first drawn into)
};

struct Sampler {
    D3D12_SAMPLER_DESC desc{};
    uint32_t id = 0;  // (its index in the sampler cache's CPU heap)
};

struct SetLayout {
    struct B {
        VkDescriptorType type;
        uint32_t count;
    };
    std::map<uint32_t, B> bindings;
};
struct Accel {
    Res* buf = nullptr;
    uint64_t offset = 0, size = 0;
    uint64_t va() const { return buf != nullptr ? buf->va + offset : 0; }
};
struct Desc {
    VkDescriptorType type = VK_DESCRIPTOR_TYPE_MAX_ENUM;
    std::vector<View*> views;
    std::vector<Sampler*> samps;
    Res* buf = nullptr;
    uint64_t off = 0, range = 0;
    Accel* accel = nullptr;
};
// A table of views on the list being recorded, and the states its resources need
struct ViewTable {
    struct Use {
        Res* r;
        D3D12_RESOURCE_STATES state;
        int sub;
    };
    D3D12_GPU_DESCRIPTOR_HANDLE at{};
    std::vector<Use> uses;
    bool writes = false;   // (a UAV among them)
    uint64_t held_at = 0;  // (state_changes() when they were all as they must be: nothing to check until it moves)
};
struct DescSet {
    const SetLayout* layout = nullptr;
    struct Item {
        uint32_t binding;
        Desc desc;
    };
    std::vector<Item> d;   // (a few: looked through)
    uint64_t version = 0;  // (another at each write, never one another set had)
    const Desc* find(uint32_t binding) const {
        for (const Item& i : d)
            if (i.binding == binding) return &i.desc;
        return nullptr;
    }
    Desc& at(uint32_t binding) {
        for (Item& i : d)
            if (i.binding == binding) return i.desc;
        return d.emplace_back(Item{binding, {}}).desc;
    }
    // its tables for the root signatures it was last bound with, on the list `list` (d3d12_commands.cpp)
    struct Bound {
        const void* table = nullptr;
        bool compute = false;
        uint64_t list = 0, version = 0;
        ViewTable* views = nullptr;
        D3D12_GPU_DESCRIPTOR_HANDLE samps{};
    } bound[4];
    uint32_t bound_next = 0;
};
struct DescPool {
    std::vector<std::unique_ptr<DescSet>> sets;
};
struct PipeLayout {
    uint32_t push_size = 0;
};

// A root signature for a set of shaders: the root constants (b0 space 30: the push constants, 32 words), SPIRV-Cross's base
// vertex / instance (b1 space 30, 2 words), then per descriptor set a table of its views and one of its samplers
struct RootSig {
    ID3D12RootSignature* rs = nullptr;
    ID3D12CommandSignature* indexed_sig = nullptr;  // (the indirect draws': d3d12_commands.cpp)
    ID3D12CommandSignature* draw_sig = nullptr;     // (the same, without indices)
    struct Slot {
        uint32_t binding;
        Kind kind;
        ViewKind view;
        uint32_t count;
        uint32_t offset;  // (in the table)
    };
    struct Table {
        int view_param = -1, samp_param = -1;
        uint32_t nviews = 0, nsamps = 0;
        std::vector<Slot> views, samps;
    };
    Table sets[4];
};

struct Pipe {
    bool compute = false;
    vk::GraphicsPipelineDesc desc{};
    const ShaderInfo* vs = nullptr;
    const ShaderInfo* fs = nullptr;
    const ShaderInfo* cs = nullptr;
    RootSig* rs = nullptr;
    std::vector<std::pair<uint64_t, ID3D12PipelineState*>> psos;  // (by the target's formats)
    ID3D12PipelineState* cpso = nullptr;
    uint32_t strides[16] = {};
};

struct QueryPool {
    VkQueryType type = VK_QUERY_TYPE_TIMESTAMP;
    uint32_t count = 0;
    ID3D12QueryHeap* heap = nullptr;
    Res* readback = nullptr;  // (count 64-bit values)
};

// ---- the layer's core (d3d12_context.cpp) ----
struct Ctx;
extern Ctx* g;

DXGI_FORMAT dxgi_format(VkFormat f);           // (a view's or a vertex attribute's)
DXGI_FORMAT dxgi_resource_format(VkFormat f);  // (the resource's: typeless for a depth format)
uint32_t format_bytes(VkFormat f);

ID3D12Device5* device();
ID3D12GraphicsCommandList4* list_of(VkCommandBuffer cb);
VkCommandBuffer frame_token();
VkCommandBuffer batch_token();
bool in_frame();

// (`accel`: an acceleration structure's storage, kept in RAYTRACING_ACCELERATION_STRUCTURE state, never transitioned)
Res* create_buffer_res(uint64_t size, bool cpu, bool readback, const char* use, bool accel = false);
Res* buffer_at(uint64_t va);  // (the buffer holding a GPU address: the acceleration structures' inputs and scratch)
Res* create_image_res(uint32_t w, uint32_t h, VkFormat fmt, uint32_t layers, uint32_t mips, bool cube, VkImageUsageFlags usage, const char* use);
void retire(std::function<void()> fn);  // (run once the GPU is past everything recorded so far)
void retire_res(Res* r);
// memory for a copy into an image, from the CPU: the frame's ring inside a frame, the upload batch's between frames; at a multiple of 512
vk::RingAlloc staging(uint64_t bytes);
void retire_view(View* v);

// the states, the barriers put in before each use (`sub` -1: every subresource)
void use(ID3D12GraphicsCommandList4* l, Res* r, D3D12_RESOURCE_STATES s, int sub = -1);
uint64_t state_changes();  // (how many transitions use() has asked for: the same number, every resource as it was)
void flush_barriers(ID3D12GraphicsCommandList4* l);
void uav_barrier(ID3D12GraphicsCommandList4* l);

// the shader-visible descriptors: `n` in a row for this list's work (their CPU handle, GPU handle)
void alloc_descriptors(uint32_t n, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu);
uint32_t descriptor_size();
// a sampler table for these samplers (cached: the same list, the same table)
D3D12_GPU_DESCRIPTOR_HANDLE sampler_table(const std::vector<Sampler*>& samps);
Sampler* null_sampler();
// render target / depth views (CPU heaps)
D3D12_CPU_DESCRIPTOR_HANDLE rtv_of(View* v);
D3D12_CPU_DESCRIPTOR_HANDLE dsv_of(View* v, bool read_only_depth = false);
D3D12_CPU_DESCRIPTOR_HANDLE scratch_rtv(Res* r, uint32_t mip, uint32_t layer);
D3D12_CPU_DESCRIPTOR_HANDLE scratch_dsv(Res* r, uint32_t mip, uint32_t layer);

// the views made into a table (descriptors.cpp)
void write_srv(D3D12_CPU_DESCRIPTOR_HANDLE h, ViewKind vk, View* v, uint32_t base_mip_override = ~0u);
void write_null(D3D12_CPU_DESCRIPTOR_HANDLE h, Kind kind, ViewKind vk);

// the layer's commands (d3d12_commands.cpp)
void install_commands();
void install_rt_commands();  // (d3d12_rt.cpp: the acceleration structures)
bool rt_supported(ID3D12Device5* dev);
void reset_draw_state();
void sampler_tables_moved();  // (the sampler heap begun again: the tables set so far are looked for again)
uint64_t ring_waits();         // (<PREFIX>D3D12_STATS: how often the descriptor ring was waited for,
uint64_t ring_spills();        // and how often the frame ring was full)
void reset_list_state();  // (the same work goes on in a list begun again: what Vulkan's commands bound stays, to be set on it)
void blend_constants_reset();
const std::vector<ShaderInfo>& shaders();
const ShaderInfo* shader_of(const void* spirv);
const ShaderInfo* shader_by_name(const char* name);
bool shaders_have_flat_inputs();  // (they need the device's barycentrics: gen_shaders.py)
RootSig* root_sig_for(const ShaderInfo* a, const ShaderInfo* b);
// the blit (vkCmdBlitImage, vk::blit_image, the present): src's level and layer into dst's rectangle
void blit(ID3D12GraphicsCommandList4* l, Res* src, uint32_t src_mip, uint32_t src_layer, int sx0, int sy0, int sx1, int sy1,
          D3D12_CPU_DESCRIPTOR_HANDLE dst_rtv, DXGI_FORMAT dst_fmt, bool dst_depth, uint32_t dst_w, uint32_t dst_h, int dx0, int dy0,
          int dx1, int dy1, bool linear);
void begin_target_on(ID3D12GraphicsCommandList4* l);  // (the current target set on the list again, after a blit)
void destroy_pipe(Pipe* p);
// a pipeline state (null: refused, its code in `why`), never kept here
ID3D12PipelineState* make_pso(const Pipe& p, DXGI_FORMAT rtv, DXGI_FORMAT dsv, HRESULT* why);
ID3D12PipelineState* make_compute_pso(const ShaderInfo& cs, const RootSig& rs, HRESULT* why);
bool start_shaders_work(std::string& why);  // (d3d12_check.cpp: set_start_shaders')
std::string hr_text(HRESULT hr);            // (its number and Windows' words for it)
void report_info_queue();                   // (the debug layer's messages, when it is on, to the log)

void log_once(const char* key, const char* fmt, ...);
void prof_install(bool on);  // (the profiler's GPU side: d3d12_context.cpp)
void prof_begin_frame();
D3D12_COMPARISON_FUNC compare_func(VkCompareOp op);
void add_fixup_impl(Res* stage, uint64_t stage_off, uint32_t pitch, uint32_t row_bytes, uint32_t rows, Res* dst, uint64_t dst_off);

}  // namespace rac::d3d12
