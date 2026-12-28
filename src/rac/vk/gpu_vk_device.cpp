// rac::gpu::Device on Vulkan (rac/vk/gpu_vk_device.h). From deadlocked-native-game 8fb60ae src/render/vk/vk_mrp_device.cpp
// (VkMrpDevice, read only), on the facade's terms: the game's shader table in place of MrpShader's, the alpha's own blend
// factors, the provoking vertex, a sampler per Sampler, the inline data, rectangles uploaded and read back, blits, the depth
// cleared to a value, a slot count chosen at init. (Deadlocked's upload_rows / read_rows, the GS's: the games', docs/gpu-device.md 3.)
//
// The objects:
// - mapped buffers (host-visible, coherent);
// - images with their mips and layers (a Texture's view an array, the others' 2D);
// - one descriptor set layout for every shader (gpu_device.h's Bindings), one pipeline layout with kPushBytes of push
//   constants; set 1: a target's pixel as an input attachment (local read: PipeKey::reads_target);
// - a compute pipeline per compute shader, a graphics pipeline per PipeKey.
// Each slot has a command buffer, a fence, a descriptor pool reset when the slot begins (a set per draw or dispatch, shared by
// draws binding the same) and a ring for the inline data. Rendering is dynamic. An image's layout is tracked for all of its
// subresources at once.
#include <rac/vk/gpu_vk_device.h>
#include <rac/facade/index_range.h>
#ifndef RAC_GPU_VK_STANDALONE  // (tests/gpu_vk builds this file alone, on its own headless device)
#include <rac/vk/vk_context.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace rac::vk {

namespace {

using namespace rac::gpu;

constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
// a colour image's format by its kind, and its index in a pipeline's key (PipeKey::pad[0]'s low bits; 0x80: no depth)
constexpr VkFormat kColorFormats[] = {kColorFormat, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8_UNORM, VK_FORMAT_R16G16_SFLOAT};
constexpr std::uint8_t format_index(ImageKind k) {
    return k == ImageKind::ColorF16 ? 1 : k == ImageKind::ColorR8 ? 2 : k == ImageKind::ColorRG16F ? 3 : 0;
}
constexpr bool color_kind(ImageKind k) { return k == ImageKind::ColorF16 || k == ImageKind::ColorR8 || k == ImageKind::ColorRG16F; }
constexpr std::uint8_t kNoDepth = 0x80;
constexpr std::uint32_t kStencilStart = 0x80;
constexpr std::uint8_t kJoined = 0x40;  // (another renderer's formats: the low bits' entry of joined_)
constexpr std::uint32_t kSetsPerSlot = 4096;
constexpr std::uint32_t kTextureBinding = kBuffers, kFrameBinding = kBuffers + 1, kInlineBinding = kBuffers + 2, kFrame1Binding = kBuffers + 3;
constexpr std::uint64_t kInlineRing = 4u << 20;  // a slot's inline data (4 MiB: 4096 draws of a 1 KiB CLUT)

template <class T>
T vk_struct(VkStructureType type) {
    T t{};
    t.sType = type;
    return t;
}

struct VBuf final : Buffer {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
};
struct VImg final : Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageView view2d = VK_NULL_HANDLE;  // (a one-layer Texture: a 2D view, for binding 9)
    VkImageView att = VK_NULL_HANDLE;     // (a Color* image: its mip 0, drawn into; `view` has all its mips, sampled)
    VkDeviceMemory sub_mem = VK_NULL_HANDLE;  // (a Texture in a shared block: the device's, mem stays null)
    VkDeviceSize sub_off = 0;
    std::uint32_t sub_key = 0;
    VkImageLayout own = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout* layout = &own;  // (a wrapped image's: its owner's)
    bool wrapped = false;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    std::vector<VkImageView> layer_views;    // (a DepthLayers: each layer's, made when it is first drawn into)
    VkDescriptorSet fbset = VK_NULL_HANDLE;  // (a target, with local read: its pixels as set 1's input attachment)
    GpuPicture pic;
};
const VBuf* vbuf(const Buffer* b) { return static_cast<const VBuf*>(b); }
VImg* vimg(Image* i) { return static_cast<VImg*>(i); }
const VImg* vimg(const Image* i) { return static_cast<const VImg*>(i); }

static_assert(sizeof(PipeKey) == 32, "PipeKey has no padding (its hash and == read its bytes)");
struct KeyHash {
    std::size_t operator()(const PipeKey& k) const {
        std::uint64_t h = 0xcbf29ce484222325ull;
        const auto* p = reinterpret_cast<const std::uint8_t*>(&k);
        for (std::size_t i = 0; i < sizeof k; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
        return static_cast<std::size_t>(h);
    }
};
struct KeyEq {
    bool operator()(const PipeKey& a, const PipeKey& b) const { return std::memcmp(&a, &b, sizeof a) == 0; }
};

class VkGpuDevice final : public Device {
public:
    explicit VkGpuDevice(const GpuContext& c) : c_(c), dev_(c.device) {}
    ~VkGpuDevice() override;

    bool init(const ShaderTable& shaders, int slots, std::string& error) override;
    const Caps& caps() const override { return caps_; }
    const char* tag() const override { return "gpu-vk"; }

    Buffer* make_buffer(BufferKind kind, std::uint64_t size) override;
    void destroy(Buffer* b) override;
    Image* make_image(ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) override;
    void destroy(Image* im) override;
    Image* wrap_image(ImageKind kind, std::uint32_t w, std::uint32_t h, const void* native) override;
    const void* picture(Image* mi) override {
        VImg& im = *vimg(mi);
        im.pic = GpuPicture{im.image, im.view};
        return &im.pic;
    }

    void wait_slot(int slot) override;
    void begin_slot(int slot) override;
    std::uint64_t submit_slot(int slot) override;
    void wait_idle() override;
    void begin_external(const void* cmd, int slot, bool fresh) override;
    bool begin_prologue() override;
    void end_prologue() override;
    void end_external() override {
        cmd_ = VK_NULL_HANDLE;
        forget_state();
    }
    void warm_pipelines(const PipeKey* keys, std::uint32_t n) override {
        for (std::uint32_t i = 0; i < n; ++i) graphics(keys[i]);
    }
    std::vector<std::uint8_t> pipeline_cache_data() override;
    void set_gpu_time(GpuTimeFn fn, void* user) override { time_fn_ = fn, time_user_ = user; }
    void pass_begin(int lane, const char* name) override;
    void pass_end() override;

    void upload_image(Image* im, std::uint32_t layer, std::uint32_t mip, const Buffer* src, std::uint64_t off) override;
    void upload_rect(Image* im, Rect r, const Buffer* src, std::uint64_t off) override;
    void clear_image(Image* im, const float rgba[4]) override;
    void clear_depth(Image* depth, float value) override;
    void copy_regions(Image* src, Image* dst, const CopyRegion* r, std::uint32_t n) override;
    void blit_image(Image* src, Rect s, Image* dst, Rect d, bool linear) override;
    void read_image(Image* im, Buffer* dst, std::uint64_t off) override;
    void read_rect(Image* im, Rect r, Buffer* dst, std::uint64_t off) override;
    void sample(Image* im) override { to_layout(*vimg(im), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); }
    void make_mips(Image* im) override;

    void dispatch(ShaderId cs, const Bindings& b, std::uint32_t gx, std::uint32_t gy, std::uint32_t gz) override;
    void barrier_compute_to_draw() override;

    void begin_rendering(Image* target, Image* depth, const float* clear_rgba, const float* clear_depth) override;
    void end_rendering() override {
        vkCmdEndRendering(cmd_);
        rendering_ = false;
    }
    bool begin_depth(Image* map, std::uint32_t layer, const float* clear) override;
    bool join_rendering(std::uint32_t colour, std::uint32_t depth, std::uint32_t stencil) override;
    void clear_stencil(const Rect& area) override;
    void leave_rendering() override {
        target_ = nullptr;
        rendering_ = false;
    }
    void set_viewport(float x, float y, float w, float h, float zmin, float zmax) override;
    void set_scissor(Rect r) override;
    bool draw(const PipeKey& k, const Bindings& b, std::uint32_t first, std::uint32_t count) override;
    bool draw_indexed(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase) override;
    bool draw_instanced(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                        std::uint32_t first_inst, std::uint32_t ninst) override;
    bool draw_indirect(const PipeKey& k, const Bindings& b, const Buffer* cmds, std::uint64_t off, std::uint32_t n) override;

private:
    struct Slot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkCommandBuffer pre = VK_NULL_HANDLE;  // (Caps::prologue) submitted before cmd
        bool pre_used = false, external = false;
        VkFence fence = VK_NULL_HANDLE;
        VkDescriptorPool sets = VK_NULL_HANDLE;
        std::vector<VkDescriptorPool> more;  // (pools added when `sets` runs out; reset with it)
        std::size_t more_used = 0;
        bool submitted = false;
        VkQueryPool queries = VK_NULL_HANDLE;  // (Caps::timestamps) two a pass
        struct Pass {
            int lane;
            const char* name;
        };
        std::array<Pass, kPasses> passes{};
        int npass = 0;
        bool pass_open = false;
        double submit_ms = 0;
        VBuf* ring = nullptr;  // the inline data
        std::uint64_t ring_used = 0;
        // the last set made in the slot and what it binds: draws with the same share it
        VkDescriptorSet last = VK_NULL_HANDLE;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> inline_ids;  // (Bindings::inline_id) id, its place in the ring
        // every set made in the slot, by what it binds: a draw binding what an earlier one did takes its set (a GS frame alternates
        // a few textures: rac2's device keeps a set per image; a set's writes cost more than its bind)
        struct SetKey {
            const Image* tex;
            const Image* frame;
            const Image* frame1;
            std::uint32_t sampler;  // (the three samplers' bits)
            std::uint64_t inl;
            std::array<const Buffer*, kBuffers> buf;
            std::array<std::uint64_t, kBuffers> off;
            bool operator==(const SetKey&) const = default;
        };
        struct SetKeyHash {
            std::size_t operator()(const SetKey& k) const {
                std::uint64_t h = reinterpret_cast<std::uintptr_t>(k.tex) * 0x9e3779b97f4a7c15ull ^ reinterpret_cast<std::uintptr_t>(k.frame) ^
                                  reinterpret_cast<std::uintptr_t>(k.frame1) << 1;
                h = (h ^ k.sampler ^ (k.inl << 8)) * 0xff51afd7ed558ccdull;
                for (int i = 0; i < kBuffers; ++i)
                    h = (h ^ reinterpret_cast<std::uintptr_t>(k.buf[static_cast<std::size_t>(i)]) ^ k.off[static_cast<std::size_t>(i)]) * 0xc4ceb9fe1a85ec53ull;
                return static_cast<std::size_t>(h ^ (h >> 29));
            }
        };
        std::unordered_map<SetKey, VkDescriptorSet, SetKeyHash> made;
        SetKey last_key{};  // (what `last` binds)
    };
    VkDescriptorPool make_pool(VkDescriptorPoolCreateFlags flags = 0);
    bool make_queries(Slot& s) {
        if (!caps_.timestamps) return true;
        auto qi = vk_struct<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 2 * kPasses;
        return vkCreateQueryPool(dev_, &qi, nullptr, &s.queries) == VK_SUCCESS;
    }
    void reset_sets(Slot& s);
    void forget_sets(const void* gone) {  // (an image or buffer destroyed: no set made with it taken again, as rac2's device frees its image's)
        for (Slot& s : slots_) s.made.clear(), s.last = VK_NULL_HANDLE;
        for (auto it = kept_.begin(); it != kept_.end();) {
            const Slot::SetKey& k = it->first;
            bool hit = k.tex == gone || k.frame == gone || k.frame1 == gone;
            for (const Buffer* b : k.buf) hit = hit || b == gone;
            if (!hit) {
                ++it;
                continue;
            }
            if (it->second.set == last_set_) last_set_ = VK_NULL_HANDLE;
            vkFreeDescriptorSets(dev_, it->second.pool, 1, &it->second.set);
            it = kept_.erase(it);
        }
    }
    struct Kept {
        VkDescriptorSet set;
        VkDescriptorPool pool;
    };
    // the sets without inline data, kept across the slots' frames until something they bind is destroyed (a slot's own sets
    // go with its frame: a GS frame binds the same few hundred textures every frame)
    std::unordered_map<Slot::SetKey, Kept, Slot::SetKeyHash> kept_;
    std::vector<VkDescriptorPool> kept_pools_;
    VkDescriptorSet kept_set();
    // The textures' memory in shared blocks, as rac2's device keeps it: a GS level makes and frees thousands of small textures,
    // and a vkAllocateMemory each costs a kernel object (on the 890M, most of a texture's making). Power-of-two classes from
    // 4 KB to 4 MB, each aligned to its size, carved from 32 MB blocks; a freed one kept for the next of its class; the blocks
    // freed with the device, or, when an allocation fails, those no texture is in (allocate).
    struct SubBlock {
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize used = 0;
        std::uint32_t live = 0;  // the textures in it
    };
    static constexpr VkDeviceSize kSubBlock = 32ull << 20, kSubMax = 4ull << 20;
    std::vector<SubBlock> sub_blocks_;
    std::unordered_map<std::uint32_t, std::size_t> sub_cur_;  // (by memory type: the block being carved)
    std::unordered_map<std::uint32_t, std::vector<std::pair<VkDeviceMemory, VkDeviceSize>>> sub_free_;  // (by type << 8 | class)
    SubBlock& block_of(VkDeviceMemory mem) {
        return *std::find_if(sub_blocks_.begin(), sub_blocks_.end(), [mem](const SubBlock& b) { return b.mem == mem; });
    }
    bool drop_empty_blocks() {
        bool any = false;
        for (SubBlock& b : sub_blocks_) {
            if (b.mem == VK_NULL_HANDLE || b.live != 0) continue;
            for (auto& [k, fl] : sub_free_) std::erase_if(fl, [&b](const auto& f) { return f.first == b.mem; });
            vkFreeMemory(dev_, b.mem, nullptr);
            b.mem = VK_NULL_HANDLE;
            any = true;
        }
        if (!any) return false;
        std::vector<SubBlock> left;
        std::unordered_map<std::uint32_t, std::size_t> cur;
        for (std::size_t i = 0; i < sub_blocks_.size(); ++i) {
            if (sub_blocks_[i].mem == VK_NULL_HANDLE) continue;
            for (const auto& [type, at] : sub_cur_)
                if (at == i) cur[type] = left.size();
            left.push_back(sub_blocks_[i]);
        }
        sub_blocks_ = std::move(left), sub_cur_ = std::move(cur);
        return true;
    }
    bool allocate(const VkMemoryAllocateInfo& mai, VkDeviceMemory& mem) {
        if (vkAllocateMemory(dev_, &mai, nullptr, &mem) == VK_SUCCESS) return true;
        if (drop_empty_blocks() && vkAllocateMemory(dev_, &mai, nullptr, &mem) == VK_SUCCESS) return true;
        mem = VK_NULL_HANDLE;
        return false;
    }
    bool sub_alloc(const VkMemoryRequirements& req, std::uint32_t type, VkDeviceMemory& mem, VkDeviceSize& off, std::uint32_t& key) {
        VkDeviceSize size = 4096;
        std::uint32_t cls = 12;
        while (size < req.size || size < req.alignment) size <<= 1, ++cls;
        if (size > kSubMax || type > 0xffffffu) return false;
        key = type << 8 | cls;
        if (auto& fl = sub_free_[key]; !fl.empty()) {
            mem = fl.back().first, off = fl.back().second;
            fl.pop_back();
            ++block_of(mem).live;
            return true;
        }
        const auto cur = sub_cur_.find(type);
        SubBlock* b = cur != sub_cur_.end() ? &sub_blocks_[cur->second] : nullptr;
        if (b == nullptr || ((b->used + size - 1) & ~(size - 1)) + size > kSubBlock) {
            auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
            mai.allocationSize = kSubBlock;
            mai.memoryTypeIndex = type;
            SubBlock nb;
            if (!allocate(mai, nb.mem)) return false;
            sub_blocks_.push_back(nb);
            sub_cur_[type] = sub_blocks_.size() - 1;
            b = &sub_blocks_.back();
        }
        off = (b->used + size - 1) & ~(size - 1);
        b->used = off + size;
        ++b->live;
        mem = b->mem;
        return true;
    }
    void ready_defaults();
    std::uint32_t memory_type(std::uint32_t bits, VkMemoryPropertyFlags want) const;
    void to_layout(VImg& im, VkImageLayout to);
    VkSampler sampler(const Sampler& s);
    VkPipeline graphics(const PipeKey& k);
    VkPipeline compute(ShaderId cs);
    VkShaderModule module(ShaderId id, ShaderStage want) const;
    bool make_fbset(VImg& im);
    bool bind(VkPipelineBindPoint point, VkPipeline pipe, const Bindings& b);
    bool before_draw(const PipeKey& k, const Bindings& b);
    void report_times(Slot& s);
    void set_blend_const(float c) {
        if (have_bc_ && std::memcmp(&c, &last_bc_, sizeof c) == 0) return;
        const float bc[4] = {c, c, c, c};
        vkCmdSetBlendConstants(cmd_, bc);
        have_bc_ = true, last_bc_ = c;
    }
    // what the command buffer has bound (graphics): a draw binds only what changed (forgotten where another recorder may have
    // bound its own: a new slot, an external command buffer's start and end, a dispatch for the push constants)
    VkPipeline last_pipe_ = VK_NULL_HANDLE;
    VkDescriptorSet last_set_ = VK_NULL_HANDLE;
    std::array<std::uint8_t, kPushBytes> last_push_{};
    std::uint32_t last_push_n_ = 0;
    int last_depth_ = -1;  // depth_test | depth_write << 8
    bool have_bc_ = false;
    float last_bc_ = 0.0f;
    bool have_sc_ = false;  // (the scissor and the vertex buffers bound, as rac2's device keeps them)
    VkRect2D last_sc_{};
    std::array<VkBuffer, 2> last_vb_{};
    std::array<VkDeviceSize, 2> last_vo_{};
    std::uint32_t last_vn_ = 0;
    VkBuffer last_ib_ = VK_NULL_HANDLE;
    bool has_stencil() const { return rendering_ && (rt_key_ & kNoDepth) == 0 && (rt_key_ & kJoined) != 0 && joined_[rt_key_ & (kJoined - 1u)][2] != VK_FORMAT_UNDEFINED; }
    std::uint8_t joined_key(const std::array<VkFormat, 3>& f);
    VkFormat stencil_format_ = VK_FORMAT_UNDEFINED;  // ImageKind::DepthStencil's
    std::vector<std::array<VkFormat, 3>> joined_;  // the formats join_rendering was given: colour, depth, stencil
    std::uint8_t rt_key_ = 0;  // (the rendering's formats, a pipeline key's pad[0]: begin_rendering's)
    VkDescriptorSet last_fbset_ = VK_NULL_HANDLE;
    void bind_index(VkBuffer ib) {
        if (ib == last_ib_) return;
        vkCmdBindIndexBuffer(cmd_, ib, 0, VK_INDEX_TYPE_UINT32);
        last_ib_ = ib;
    }
    void forget_state() {
        last_pipe_ = VK_NULL_HANDLE, last_set_ = VK_NULL_HANDLE, last_push_n_ = 0, last_depth_ = -1, have_bc_ = false;
        have_sc_ = false, last_vn_ = 0, last_ib_ = VK_NULL_HANDLE, last_fbset_ = VK_NULL_HANDLE;
    }

    GpuContext c_;
    VkDevice dev_;
    Caps caps_;
    VkPhysicalDeviceMemoryProperties memprops_{};
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout fb_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool fb_pool_ = VK_NULL_HANDLE;
    VkImageLayout att_layout_ = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VImg* target_ = nullptr;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    std::array<VkSampler, 64> samplers_{};
    struct Module {
        VkShaderModule module = VK_NULL_HANDLE;
        ShaderStage stage = ShaderStage::Vertex;
        const char* entry = "main";
        VkPipeline compute = VK_NULL_HANDLE;
    };
    std::unordered_map<ShaderId, Module> modules_;
    std::unordered_map<PipeKey, VkPipeline, KeyHash, KeyEq> pipes_;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    std::vector<VertexLayout> layouts_;
    GpuTimeFn time_fn_ = nullptr;
    void* time_user_ = nullptr;
    double tick_ns_ = 1.0;  // (VkPhysicalDeviceLimits::timestampPeriod)
    std::vector<Slot> slots_;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    int slot_i_ = 0;
    VBuf* dummy_ = nullptr;  // (a binding left unset)
    VImg* white_ = nullptr;  // (no texture: a 1x1 white array)
    VImg* blank_ = nullptr;  // (no frame: a 1x1 picture)
    VImg* far_ = nullptr;    // (no cascades: a 1x1 depth of 1)
    bool defaults_ready_ = false;
    bool rendering_ = false;
};

VkGpuDevice::~VkGpuDevice() {
    if (dev_ == VK_NULL_HANDLE) return;
    if (c_.queue_mutex != nullptr) wait_idle();
    destroy(dummy_);
    destroy(white_);
    destroy(blank_);
    destroy(far_);
    for (Slot& s : slots_) {
        destroy(s.ring);
        if (s.queries) vkDestroyQueryPool(dev_, s.queries, nullptr);
        if (s.fence) vkDestroyFence(dev_, s.fence, nullptr);
        if (s.sets) vkDestroyDescriptorPool(dev_, s.sets, nullptr);
        for (VkDescriptorPool p : s.more) vkDestroyDescriptorPool(dev_, p, nullptr);
        if (s.pool) vkDestroyCommandPool(dev_, s.pool, nullptr);
    }
    kept_.clear();
    for (VkDescriptorPool p : kept_pools_) vkDestroyDescriptorPool(dev_, p, nullptr);
    for (const SubBlock& b : sub_blocks_) vkFreeMemory(dev_, b.mem, nullptr);
    for (auto& [k, p] : pipes_)
        if (p) vkDestroyPipeline(dev_, p, nullptr);
    for (auto& [id, m] : modules_) {
        if (m.compute) vkDestroyPipeline(dev_, m.compute, nullptr);
        if (m.module) vkDestroyShaderModule(dev_, m.module, nullptr);
    }
    for (VkSampler s : samplers_)
        if (s) vkDestroySampler(dev_, s, nullptr);
    if (cache_) vkDestroyPipelineCache(dev_, cache_, nullptr);
    if (layout_) vkDestroyPipelineLayout(dev_, layout_, nullptr);
    if (fb_pool_) vkDestroyDescriptorPool(dev_, fb_pool_, nullptr);
    if (fb_layout_) vkDestroyDescriptorSetLayout(dev_, fb_layout_, nullptr);
    if (set_layout_) vkDestroyDescriptorSetLayout(dev_, set_layout_, nullptr);
}

std::uint32_t VkGpuDevice::memory_type(std::uint32_t bits, VkMemoryPropertyFlags want) const {
    for (std::uint32_t i = 0; i < memprops_.memoryTypeCount; ++i)
        if ((bits >> i & 1u) != 0 && (memprops_.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

bool VkGpuDevice::init(const ShaderTable& shaders, int slots, std::string& error) {
    if (slots < 1 || slots > kMaxSlots || c_.queue_mutex == nullptr) {
        error = "init: 1 .. kMaxSlots slots and a queue mutex wanted";
        return false;
    }
    vkGetPhysicalDeviceMemoryProperties(c_.physical, &memprops_);
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(c_.physical, &props);
    caps_.dst_read = c_.local_read;
    caps_.indexed = caps_.instanced = caps_.indirect = caps_.compute = true;
    caps_.prologue = true;
    caps_.provoking_last = c_.provoking_vertex;
    caps_.dynamic_depth = true;  // (Vulkan 1.3: extended dynamic state is core)
    caps_.color_formats = true;
    caps_.shadow_maps = true;
    {
        std::uint32_t nq = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(c_.physical, &nq, nullptr);
        std::vector<VkQueueFamilyProperties> qf(nq);
        vkGetPhysicalDeviceQueueFamilyProperties(c_.physical, &nq, qf.data());
        caps_.timestamps = c_.queue_family < nq && qf[c_.queue_family].timestampValidBits != 0 && props.limits.timestampPeriod > 0;
        tick_ns_ = props.limits.timestampPeriod;
    }
    for (const VkFormat f : {VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT}) {  // (one of the two: every device has)
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(c_.physical, f, &fp);
        if ((fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) == 0) continue;
        stencil_format_ = f;
        break;
    }
    caps_.stencil = stencil_format_ != VK_FORMAT_UNDEFINED;
    caps_.max_image = props.limits.maxImageDimension2D;

    std::array<VkDescriptorSetLayoutBinding, kBuffers + 4> bindings{};
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(bindings.size()); ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = i == kTextureBinding || i == kFrameBinding || i == kFrame1Binding ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                                                                                         : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_ALL;
    }
    auto sli = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    sli.bindingCount = static_cast<std::uint32_t>(bindings.size());
    sli.pBindings = bindings.data();
    if (vkCreateDescriptorSetLayout(dev_, &sli, nullptr, &set_layout_) != VK_SUCCESS) {
        error = "vkCreateDescriptorSetLayout failed";
        return false;
    }
    if (c_.local_read) att_layout_ = VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR;
    const VkDescriptorSetLayoutBinding fbb{0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    auto fli = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    fli.bindingCount = 1;
    fli.pBindings = &fbb;
    const VkDescriptorPoolSize fbsize{VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 512};
    auto fpi = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    fpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    fpi.maxSets = 512;
    fpi.poolSizeCount = 1;
    fpi.pPoolSizes = &fbsize;
    if (vkCreateDescriptorSetLayout(dev_, &fli, nullptr, &fb_layout_) != VK_SUCCESS || vkCreateDescriptorPool(dev_, &fpi, nullptr, &fb_pool_) != VK_SUCCESS) {
        error = "the target's input attachment set could not be made";
        return false;
    }
    const VkDescriptorSetLayout sets[2] = {set_layout_, fb_layout_};
    const VkPushConstantRange pcr{VK_SHADER_STAGE_ALL, 0, kPushBytes};
    auto pli = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    pli.setLayoutCount = 2;
    pli.pSetLayouts = sets;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(dev_, &pli, nullptr, &layout_) != VK_SUCCESS) {
        error = "vkCreatePipelineLayout failed";
        return false;
    }
    layouts_.assign(shaders.layouts, shaders.layouts + shaders.layout_count);
    auto pci = vk_struct<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
    pci.initialDataSize = static_cast<std::size_t>(shaders.pipeline_cache_size);
    pci.pInitialData = shaders.pipeline_cache;
    if (vkCreatePipelineCache(dev_, &pci, nullptr, &cache_) != VK_SUCCESS) {  // (data the driver refuses: start empty)
        pci.initialDataSize = 0, pci.pInitialData = nullptr;
        if (vkCreatePipelineCache(dev_, &pci, nullptr, &cache_) != VK_SUCCESS) cache_ = VK_NULL_HANDLE;
    }
    for (std::uint32_t i = 0; i < shaders.count; ++i) {
        const ShaderBlob& sb = shaders.blobs[i];
        auto mci = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        mci.codeSize = static_cast<std::size_t>(sb.size);
        mci.pCode = static_cast<const std::uint32_t*>(sb.code);
        Module m;
        m.stage = sb.stage;
        m.entry = sb.entry != nullptr ? sb.entry : "main";
        if (modules_.count(sb.id) != 0 || vkCreateShaderModule(dev_, &mci, nullptr, &m.module) != VK_SUCCESS) {
            error = "shader " + std::to_string(sb.id) + ": twice in the table, or vkCreateShaderModule failed";
            return false;
        }
        modules_.emplace(sb.id, m);
    }
    slots_.resize(static_cast<std::size_t>(slots));
    for (Slot& s : slots_) {
        auto cpi = vk_struct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        cpi.queueFamilyIndex = c_.queue_family;
        auto cbi = vk_struct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbi.commandBufferCount = 1;
        auto fci = vk_struct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        if (vkCreateCommandPool(dev_, &cpi, nullptr, &s.pool) != VK_SUCCESS || (cbi.commandPool = s.pool, false) ||
            vkAllocateCommandBuffers(dev_, &cbi, &s.cmd) != VK_SUCCESS || vkAllocateCommandBuffers(dev_, &cbi, &s.pre) != VK_SUCCESS ||
            vkCreateFence(dev_, &fci, nullptr, &s.fence) != VK_SUCCESS ||
            (s.sets = make_pool()) == VK_NULL_HANDLE || !make_queries(s) || (s.ring = static_cast<VBuf*>(make_buffer(BufferKind::Storage, kInlineRing))) == nullptr) {
            error = "the slots' objects could not be made";
            return false;
        }
    }
    dummy_ = static_cast<VBuf*>(make_buffer(BufferKind::Storage, 256));
    white_ = static_cast<VImg*>(make_image(ImageKind::Texture, 1, 1, 1, 1));
    blank_ = static_cast<VImg*>(make_image(ImageKind::Picture, 1, 1, 1, 1));
    far_ = static_cast<VImg*>(make_image(ImageKind::DepthLayers, 1, 1, 1, 1));
    if (dummy_ == nullptr || white_ == nullptr || blank_ == nullptr || far_ == nullptr) {
        error = "the default binding objects could not be made";
        return false;
    }
    return true;
}

VkShaderModule VkGpuDevice::module(ShaderId id, ShaderStage want) const {
    const auto it = modules_.find(id);
    if (it == modules_.end() || it->second.stage != want) {
        std::fprintf(stderr, "[gpu-vk] shader %u: not in the table, or not that stage\n", static_cast<unsigned>(id));
        return VK_NULL_HANDLE;
    }
    return it->second.module;
}

Buffer* VkGpuDevice::make_buffer(BufferKind kind, std::uint64_t size) {
    VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    switch (kind) {
    case BufferKind::Vertex: usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT; break;
    case BufferKind::Index: usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT; break;
    case BufferKind::Indirect: usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT; break;
    case BufferKind::Storage:
    case BufferKind::Staging:
    case BufferKind::Readback: break;
    }
    auto b = std::make_unique<VBuf>();
    b->kind = kind;
    auto bci = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = size;
    bci.usage = usage;
    if (vkCreateBuffer(dev_, &bci, nullptr, &b->buf) != VK_SUCCESS) return nullptr;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev_, b->buf, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || !allocate(mai, b->mem)) {
        b->mem = VK_NULL_HANDLE;
        destroy(b.release());
        return nullptr;
    }
    vkBindBufferMemory(dev_, b->buf, b->mem, 0);
    void* p = nullptr;
    vkMapMemory(dev_, b->mem, 0, VK_WHOLE_SIZE, 0, &p);
    b->ptr = static_cast<std::uint8_t*>(p);
    b->size = size;
    return b.release();
}

void VkGpuDevice::destroy(Buffer* mb) {
    if (mb == nullptr) return;
    auto* b = static_cast<VBuf*>(mb);
    forget_sets(mb);  // (its address may come back as another's)
    if (b->buf) vkDestroyBuffer(dev_, b->buf, nullptr);
    if (b->mem) vkFreeMemory(dev_, b->mem, nullptr);
    delete b;
}

Image* VkGpuDevice::make_image(ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) {
    auto im = std::make_unique<VImg>();
    im->kind = kind;
    im->w = w;
    im->h = h;
    const bool layered = kind == ImageKind::Texture || kind == ImageKind::DepthLayers;
    im->layers = layered ? std::max(1u, layers) : 1;
    im->mips = kind == ImageKind::Texture || color_kind(kind) ? std::max(1u, mips) : 1;
    VkFormat fmt = kColorFormats[format_index(kind)];
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    switch (kind) {
    case ImageKind::Target:
        usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | (c_.local_read ? VkImageUsageFlags{VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT} : VkImageUsageFlags{0});
        break;
    case ImageKind::Depth:
        fmt = kDepthFormat;
        usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        im->aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        break;
    case ImageKind::DepthLayers:
        fmt = kDepthFormat;
        usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        im->aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        break;
    case ImageKind::DepthStencil:
        if (!caps_.stencil) return nullptr;
        fmt = stencil_format_;
        usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        im->aspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        break;
    case ImageKind::Texture:
    case ImageKind::Picture: usage |= VK_IMAGE_USAGE_SAMPLED_BIT; break;
    case ImageKind::ColorF16:
    case ImageKind::ColorR8:
    case ImageKind::ColorRG16F: usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT; break;
    }
    auto ici = vk_struct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {w, h, 1};
    ici.mipLevels = im->mips;
    ici.arrayLayers = im->layers;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    auto fail = [&]() -> Image* {
        destroy(im.release());
        return nullptr;
    };
    if (vkCreateImage(dev_, &ici, nullptr, &im->image) != VK_SUCCESS) {
        im->image = VK_NULL_HANDLE;
        return fail();
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev_, im->image, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX) return fail();
    if (kind == ImageKind::Texture && sub_alloc(req, mai.memoryTypeIndex, im->sub_mem, im->sub_off, im->sub_key)) {
        vkBindImageMemory(dev_, im->image, im->sub_mem, im->sub_off);
    } else {
        im->sub_key = 0;
        if (!allocate(mai, im->mem)) {
            im->mem = VK_NULL_HANDLE;
            return fail();
        }
        vkBindImageMemory(dev_, im->image, im->mem, 0);
    }
    auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    vci.image = im->image;
    vci.viewType = layered ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {im->aspect, 0, im->mips, 0, im->layers};
    if (vkCreateImageView(dev_, &vci, nullptr, &im->view) != VK_SUCCESS) {
        im->view = VK_NULL_HANDLE;
        return fail();
    }
    if (kind == ImageKind::Texture && im->layers == 1) {
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        if (vkCreateImageView(dev_, &vci, nullptr, &im->view2d) != VK_SUCCESS) {
            im->view2d = VK_NULL_HANDLE;
            return fail();
        }
    }
    if (color_kind(kind)) {
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.subresourceRange.levelCount = 1;
        if (vkCreateImageView(dev_, &vci, nullptr, &im->att) != VK_SUCCESS) {
            im->att = VK_NULL_HANDLE;
            return fail();
        }
    }
    if (kind == ImageKind::Target && c_.local_read && !make_fbset(*im)) return fail();
    return im.release();
}

bool VkGpuDevice::make_fbset(VImg& im) {
    auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = fb_pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &fb_layout_;
    if (vkAllocateDescriptorSets(dev_, &ai, &im.fbset) != VK_SUCCESS) {
        im.fbset = VK_NULL_HANDLE;
        return false;
    }
    VkDescriptorImageInfo di{VK_NULL_HANDLE, im.view, att_layout_};
    auto wr = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    wr.dstSet = im.fbset;
    wr.dstBinding = 0;
    wr.descriptorCount = 1;
    wr.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
    wr.pImageInfo = &di;
    vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
    return true;
}

Image* VkGpuDevice::wrap_image(ImageKind kind, std::uint32_t w, std::uint32_t h, const void* native) {
    if (kind == ImageKind::DepthStencil || native == nullptr) return nullptr;
    const auto& si = *static_cast<const GpuSharedImage*>(native);
    auto im = std::make_unique<VImg>();
    im->kind = kind;
    im->w = w;
    im->h = h;
    im->image = si.image;
    im->view = si.view;
    if (si.layout != nullptr) im->layout = si.layout;
    im->wrapped = true;
    if (kind == ImageKind::Depth || kind == ImageKind::DepthLayers) im->aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    if (kind == ImageKind::Target && c_.local_read && !make_fbset(*im)) return nullptr;
    return im.release();
}

void VkGpuDevice::destroy(Image* mi) {
    if (mi == nullptr) return;
    VImg* im = vimg(mi);
    if (im == target_) target_ = nullptr;
    forget_sets(mi);
    if (im->fbset) vkFreeDescriptorSets(dev_, fb_pool_, 1, &im->fbset);
    if (im->view && !im->wrapped) vkDestroyImageView(dev_, im->view, nullptr);
    if (im->view2d) vkDestroyImageView(dev_, im->view2d, nullptr);
    if (im->att) vkDestroyImageView(dev_, im->att, nullptr);
    for (VkImageView v : im->layer_views)
        if (v) vkDestroyImageView(dev_, v, nullptr);
    if (im->image && !im->wrapped) vkDestroyImage(dev_, im->image, nullptr);
    if (im->mem) vkFreeMemory(dev_, im->mem, nullptr);
    if (im->sub_key != 0) {  // (kept for the next of its class)
        sub_free_[im->sub_key].push_back({im->sub_mem, im->sub_off});
        --block_of(im->sub_mem).live;
    }
    delete im;
}

void VkGpuDevice::to_layout(VImg& im, VkImageLayout to) {
    // (already there: nothing, except a transfer's destination written again, whose writes must follow the earlier ones: a
    // clear, then a copy or a blit into it; the barrier below, in the same layout)
    if (*im.layout == to && to != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) return;
    auto b = vk_struct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = *im.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = {im.aspect, 0, im.mips, 0, im.layers};
    auto di = vk_struct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd_, &di);
    *im.layout = to;
}

// (as rac2's ambient occlusion makes its pyramid: mip 0 a transfer's source, each mip below a linear blit of the one above)
void VkGpuDevice::make_mips(Image* mi) {
    VImg& im = *vimg(mi);
    if (rendering_) {
        std::fprintf(stderr, "[gpu-vk] make_mips inside a rendering\n");
        return;
    }
    auto bar = [&](std::uint32_t level, std::uint32_t count, VkImageLayout from, VkImageLayout to) {
        auto b = vk_struct<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
        b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = im.image;
        b.subresourceRange = {im.aspect, level, count, 0, im.layers};
        auto di = vk_struct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
        di.imageMemoryBarrierCount = 1;
        di.pImageMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cmd_, &di);
    };
    const VkImageLayout old = *im.layout;
    bar(0, 1, old, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    for (std::uint32_t l = 1; l < im.mips; ++l) {
        bar(l, 1, old, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit bl{};
        bl.srcSubresource = {im.aspect, l - 1, 0, im.layers};
        bl.dstSubresource = {im.aspect, l, 0, im.layers};
        bl.srcOffsets[1] = {static_cast<std::int32_t>(std::max(1u, im.w >> (l - 1))), static_cast<std::int32_t>(std::max(1u, im.h >> (l - 1))), 1};
        bl.dstOffsets[1] = {static_cast<std::int32_t>(std::max(1u, im.w >> l)), static_cast<std::int32_t>(std::max(1u, im.h >> l)), 1};
        vkCmdBlitImage(cmd_, im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
        bar(l, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    bar(0, im.mips, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    *im.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

VkDescriptorPool VkGpuDevice::make_pool(VkDescriptorPoolCreateFlags flags) {
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSetsPerSlot * (kBuffers + 1)},
                                          {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * kSetsPerSlot}};
    auto dpi = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    dpi.flags = flags;
    dpi.maxSets = kSetsPerSlot;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = sizes;
    VkDescriptorPool p = VK_NULL_HANDLE;
    if (vkCreateDescriptorPool(dev_, &dpi, nullptr, &p) != VK_SUCCESS) return VK_NULL_HANDLE;
    return p;
}

VkDescriptorSet VkGpuDevice::kept_set() {  // (from the last kept pool, or a new one; pools of sets freed one by one)
    auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &set_layout_;
    VkDescriptorSet set = VK_NULL_HANDLE;
    for (std::size_t i = kept_pools_.size(); i-- > 0;) {  // (the newest first; an older one may have room again)
        ai.descriptorPool = kept_pools_[i];
        if (vkAllocateDescriptorSets(dev_, &ai, &set) == VK_SUCCESS) {
            if (i + 1 != kept_pools_.size()) std::swap(kept_pools_[i], kept_pools_.back());  // (back() is the set's pool)
            return set;
        }
        if (kept_pools_.size() - i >= 4) break;  // (looking at a few only)
    }
    const VkDescriptorPool p = make_pool(VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT);
    if (p == VK_NULL_HANDLE) {
        std::fprintf(stderr, "[gpu-vk] out of descriptor sets\n");
        return VK_NULL_HANDLE;
    }
    kept_pools_.push_back(p);
    ai.descriptorPool = p;
    if (vkAllocateDescriptorSets(dev_, &ai, &set) != VK_SUCCESS) {
        std::fprintf(stderr, "[gpu-vk] out of descriptor sets\n");
        return VK_NULL_HANDLE;
    }
    return set;
}

void VkGpuDevice::reset_sets(Slot& s) {
    vkResetDescriptorPool(dev_, s.sets, 0);
    for (std::size_t i = 0; i < s.more_used; ++i) vkResetDescriptorPool(dev_, s.more[i], 0);
    s.more_used = 0;
    s.last = VK_NULL_HANDLE;
    s.ring_used = 0;
    s.inline_ids.clear();
    s.made.clear();
}

void VkGpuDevice::ready_defaults() {  // (the white texture's and the blank picture's pixel, from the dummy buffer's first word)
    if (defaults_ready_) return;
    std::memset(dummy_->ptr, 0xff, 4);
    upload_image(white_, 0, 0, dummy_, 0);
    to_layout(*white_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const float black[4] = {0, 0, 0, 1};
    clear_image(blank_, black);
    to_layout(*blank_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    clear_depth(far_, 1.0f);
    to_layout(*far_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    defaults_ready_ = true;
}

void VkGpuDevice::wait_slot(int slot) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (!s.submitted) return;
    // (a lost device answers at once, VK_ERROR_DEVICE_LOST: said once, and the slot taken as done, its times dropped)
    const VkResult r = vkWaitForFences(dev_, 1, &s.fence, VK_TRUE, UINT64_MAX);
    vkResetFences(dev_, 1, &s.fence);
    s.submitted = false;
    if (r == VK_SUCCESS) {
        report_times(s);
        return;
    }
    s.npass = 0;
    static std::atomic<bool> said{false};
    if (!said.exchange(true)) std::fprintf(stderr, "[gpu-vk] waiting for a frame's commands failed (%d)\n", static_cast<int>(r));
}

void VkGpuDevice::report_times(Slot& s) {
    const int n = s.npass;
    s.npass = 0;
    if (n == 0 || time_fn_ == nullptr) return;
    std::array<std::uint64_t, 2 * kPasses> t{};
    if (vkGetQueryPoolResults(dev_, s.queries, 0, static_cast<std::uint32_t>(2 * n), sizeof(std::uint64_t) * 2 * static_cast<std::size_t>(n), t.data(),
                              sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return;
    for (int i = 0; i < n; ++i)
        time_fn_(time_user_, s.passes[static_cast<std::size_t>(i)].lane, s.passes[static_cast<std::size_t>(i)].name,
                 static_cast<double>(t[static_cast<std::size_t>(2 * i)]) * tick_ns_ * 1e-6, static_cast<double>(t[static_cast<std::size_t>(2 * i + 1)]) * tick_ns_ * 1e-6,
                 s.submit_ms);
}

void VkGpuDevice::pass_begin(int lane, const char* name) {
    if (!caps_.timestamps || cmd_ == VK_NULL_HANDLE) return;
    Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
    if (cmd_ != s.cmd) return;  // (between begin_external and end_external: not timed)
    if (s.pass_open) pass_end();
    if (s.npass == kPasses) return;
    s.passes[static_cast<std::size_t>(s.npass)] = {lane, name};
    vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, s.queries, static_cast<std::uint32_t>(2 * s.npass));
    s.pass_open = true;
}

void VkGpuDevice::pass_end() {
    if (cmd_ == VK_NULL_HANDLE) return;
    Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
    if (!s.pass_open || cmd_ != s.cmd) return;
    vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, s.queries, static_cast<std::uint32_t>(2 * s.npass + 1));
    ++s.npass;
    s.pass_open = false;
}

std::vector<std::uint8_t> VkGpuDevice::pipeline_cache_data() {
    std::size_t n = 0;
    if (cache_ == VK_NULL_HANDLE || vkGetPipelineCacheData(dev_, cache_, &n, nullptr) != VK_SUCCESS) return {};
    std::vector<std::uint8_t> d(n);
    if (vkGetPipelineCacheData(dev_, cache_, &n, d.data()) != VK_SUCCESS) return {};
    d.resize(n);
    return d;
}

void VkGpuDevice::begin_slot(int slot) {
    wait_slot(slot);
    slot_i_ = slot;
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    vkResetCommandPool(dev_, s.pool, 0);
    reset_sets(s);
    auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(s.cmd, &bi);
    s.pre_used = s.external = false;
    cmd_ = s.cmd;
    forget_state();
    s.npass = 0;
    s.pass_open = false;
    if (s.queries != VK_NULL_HANDLE) vkCmdResetQueryPool(cmd_, s.queries, 0, 2 * kPasses);
    ready_defaults();
}

std::uint64_t VkGpuDevice::submit_slot(int slot) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (s.pass_open) pass_end();
    vkEndCommandBuffer(s.cmd);
    if (s.pre_used) vkEndCommandBuffer(s.pre);
    const VkCommandBuffer both[2] = {s.pre, s.cmd};
    auto si = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    si.commandBufferCount = s.pre_used ? 2 : 1;
    si.pCommandBuffers = s.pre_used ? both : &s.cmd;
    const auto t0 = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(*c_.queue_mutex);
    const auto waited = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    s.submit_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    // (a submit refused leaves the fence unsignalled: the slot is not waited on, else the wait would never end)
    const VkResult r = vkQueueSubmit(c_.queue, 1, &si, s.fence);
    s.submitted = r == VK_SUCCESS;
    if (r != VK_SUCCESS) {
        s.npass = 0;
        static std::atomic<bool> said{false};
        if (!said.exchange(true)) std::fprintf(stderr, "[gpu-vk] vkQueueSubmit failed (%d)\n", static_cast<int>(r));
    }
    cmd_ = VK_NULL_HANDLE;
    return static_cast<std::uint64_t>(waited);
}

void VkGpuDevice::wait_idle() {
    std::lock_guard<std::mutex> lock(*c_.queue_mutex);
    vkQueueWaitIdle(c_.queue);
}

void VkGpuDevice::begin_external(const void* cmd, int slot, bool fresh) {
    slot_i_ = slot;
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (fresh) reset_sets(s);
    s.external = true;
    s.last = VK_NULL_HANDLE;
    cmd_ = static_cast<VkCommandBuffer>(const_cast<void*>(cmd));
    forget_state();
    ready_defaults();
}

bool VkGpuDevice::begin_prologue() {
    Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
    if (s.external || cmd_ != s.cmd) return false;
    if (!s.pre_used) {
        auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(s.pre, &bi);
        s.pre_used = true;
    }
    cmd_ = s.pre;
    forget_state();
    return true;
}

void VkGpuDevice::end_prologue() {
    Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
    if (cmd_ != s.pre) return;
    cmd_ = s.cmd;
    forget_state();
}

void VkGpuDevice::upload_image(Image* mt, std::uint32_t layer, std::uint32_t mip, const Buffer* src, std::uint64_t off) {
    VImg& t = *vimg(mt);
    to_layout(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy r{};
    r.bufferOffset = off;
    r.imageSubresource = {t.aspect, mip, layer, 1};
    r.imageExtent = {std::max(1u, t.w >> mip), std::max(1u, t.h >> mip), 1};
    vkCmdCopyBufferToImage(cmd_, vbuf(src)->buf, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
}

void VkGpuDevice::upload_rect(Image* mt, Rect rc, const Buffer* src, std::uint64_t off) {
    if (rc.w == 0 || rc.h == 0) return;
    VImg& t = *vimg(mt);
    to_layout(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy r{};
    r.bufferOffset = off;
    r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    r.imageOffset = {rc.x, rc.y, 0};
    r.imageExtent = {rc.w, rc.h, 1};
    vkCmdCopyBufferToImage(cmd_, vbuf(src)->buf, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
}

void VkGpuDevice::clear_image(Image* mi, const float rgba[4]) {
    VImg& im = *vimg(mi);
    if (im.aspect == VK_IMAGE_ASPECT_DEPTH_BIT) return clear_depth(mi, rgba[0]);
    to_layout(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkImageSubresourceRange range{im.aspect, 0, im.mips, 0, im.layers};
    VkClearColorValue c{};
    for (int i = 0; i < 4; ++i) c.float32[i] = rgba[i];
    vkCmdClearColorImage(cmd_, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c, 1, &range);
}

void VkGpuDevice::clear_depth(Image* mi, float value) {
    VImg& im = *vimg(mi);
    to_layout(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkImageSubresourceRange range{im.aspect, 0, im.mips, 0, im.layers};
    const VkClearDepthStencilValue z{value, 0};
    vkCmdClearDepthStencilImage(cmd_, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &z, 1, &range);
}

void VkGpuDevice::copy_regions(Image* ms, Image* md, const CopyRegion* r, std::uint32_t n) {
    if (n == 0) return;
    VImg &src = *vimg(ms), &dst = *vimg(md);
    to_layout(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    std::vector<VkImageCopy> regions(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        VkImageCopy& c = regions[i];
        c.srcSubresource = {src.aspect, 0, 0, 1};
        c.dstSubresource = {dst.aspect, 0, 0, 1};
        c.srcOffset = {r[i].sx, r[i].sy, 0};
        c.dstOffset = {r[i].dx, r[i].dy, 0};
        c.extent = {r[i].w, r[i].h, 1};
    }
    vkCmdCopyImage(cmd_, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, n, regions.data());
}

void VkGpuDevice::blit_image(Image* ms, Rect s, Image* md, Rect d, bool linear) {
    if (s.w == 0 || s.h == 0 || d.w == 0 || d.h == 0) return;
    VImg &src = *vimg(ms), &dst = *vimg(md);
    to_layout(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit b{};
    b.srcSubresource = {src.aspect, 0, 0, 1};
    b.dstSubresource = {dst.aspect, 0, 0, 1};
    b.srcOffsets[0] = {s.x, s.y, 0};
    b.srcOffsets[1] = {s.x + static_cast<std::int32_t>(s.w), s.y + static_cast<std::int32_t>(s.h), 1};
    b.dstOffsets[0] = {d.x, d.y, 0};
    b.dstOffsets[1] = {d.x + static_cast<std::int32_t>(d.w), d.y + static_cast<std::int32_t>(d.h), 1};
    vkCmdBlitImage(cmd_, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                   linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

void VkGpuDevice::read_image(Image* mi, Buffer* dst, std::uint64_t off) { read_rect(mi, {0, 0, mi->w, mi->h}, dst, off); }

void VkGpuDevice::read_rect(Image* mi, Rect rc, Buffer* dst, std::uint64_t off) {
    if (rc.w == 0 || rc.h == 0) return;
    VImg& im = *vimg(mi);
    const VkImageLayout back = *im.layout;
    to_layout(im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy r{};
    r.bufferOffset = off;
    r.imageSubresource = {im.aspect, 0, 0, 1};
    r.imageOffset = {rc.x, rc.y, 0};
    r.imageExtent = {rc.w, rc.h, 1};
    vkCmdCopyImageToBuffer(cmd_, im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, static_cast<VBuf*>(dst)->buf, 1, &r);
    // (the copy visible to the CPU once the slot is done)
    auto mb = vk_struct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
    mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    auto di = vk_struct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd_, &di);
    if (back != VK_IMAGE_LAYOUT_UNDEFINED) to_layout(im, back);
}

namespace {
unsigned sampler_bits(const Sampler& s) {
    return (s.linear ? 1u : 0u) | (s.mip_linear ? 2u : 0u) | (s.clamp_u ? 4u : 0u) | (s.clamp_v ? 8u : 0u) | (s.anisotropic && s.linear ? 16u : 0u) |
           (s.compare ? 32u : 0u);
}
}  // namespace

VkSampler VkGpuDevice::sampler(const Sampler& s) {
    const unsigned i = sampler_bits(s);
    VkSampler& p = samplers_[i];
    if (p != VK_NULL_HANDLE) return p;
    auto sci = vk_struct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sci.magFilter = sci.minFilter = s.linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sci.mipmapMode = s.mip_linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = s.clamp_u ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeV = s.clamp_v ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = VK_LOD_CLAMP_NONE;
    sci.compareEnable = s.compare ? VK_TRUE : VK_FALSE;
    sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    if (s.anisotropic && s.linear && c_.anisotropy) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(c_.physical, &props);
        sci.anisotropyEnable = VK_TRUE;
        sci.maxAnisotropy = std::min(16.0f, props.limits.maxSamplerAnisotropy);
    }
    if (vkCreateSampler(dev_, &sci, nullptr, &p) != VK_SUCCESS) p = VK_NULL_HANDLE;
    return p;
}

bool VkGpuDevice::bind(VkPipelineBindPoint point, VkPipeline pipe, const Bindings& b) {
    if (pipe == VK_NULL_HANDLE) return false;
    VImg* tex = b.texture != nullptr ? const_cast<VImg*>(vimg(b.texture)) : white_;
    VImg* fr = b.frame != nullptr ? const_cast<VImg*>(vimg(b.frame)) : blank_;
    VImg* fr1 = b.frame1 != nullptr ? const_cast<VImg*>(vimg(b.frame1)) : b.frame1_sampler.compare ? far_ : blank_;
    if (tex->kind != ImageKind::Texture || (fr->kind == ImageKind::Texture && fr->view2d == VK_NULL_HANDLE) ||
        (fr1->kind == ImageKind::Texture && fr1->view2d == VK_NULL_HANDLE)) {
        std::fprintf(stderr, "[gpu-vk] Bindings: the texture must be a Texture, a frame a Target, Picture, Depth, Color* or one-layer Texture\n");
        return false;
    }
    if (b.sampler.compare || b.frame_sampler.compare || fr->kind == ImageKind::DepthLayers ||
        (fr1->kind == ImageKind::DepthLayers) != (b.frame1_sampler.compare != 0)) {
        std::fprintf(stderr, "[gpu-vk] Bindings: a DepthLayers is frame1's, with Sampler::compare\n");
        return false;
    }
    for (VImg* im : {tex, fr, fr1})
        if (*im->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            if (rendering_) {  // (no barrier inside a rendering: sample() before it)
                std::fprintf(stderr, "[gpu-vk] an image sampled inside a rendering without sample() before it\n");
                return false;
            }
            to_layout(*im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    Slot& sl = slots_[static_cast<std::size_t>(slot_i_)];
    std::uint64_t inl = UINT64_MAX;
    if (b.inline_size != 0 && b.inline_id != 0)
        for (const auto& [id, at] : sl.inline_ids)
            if (id == b.inline_id) inl = at;
    if (b.inline_size != 0 && inl == UINT64_MAX) {
        if (b.inline_size > kInlineBytes || b.inline_data == nullptr) return false;
        const std::uint64_t at = (sl.ring_used + 255) & ~std::uint64_t{255};
        if (at + b.inline_size > sl.ring->size) {
            std::fprintf(stderr, "[gpu-vk] out of inline data in a slot\n");
            return false;
        }
        std::memcpy(sl.ring->ptr + at, b.inline_data, b.inline_size);
        sl.ring_used = at + b.inline_size;
        inl = at;
        if (b.inline_id != 0) sl.inline_ids.emplace_back(b.inline_id, at);
    }
    const auto sm = static_cast<std::uint32_t>(sampler_bits(b.sampler) | sampler_bits(b.frame_sampler) << 6 | sampler_bits(b.frame1_sampler) << 12);
    Slot::SetKey sk{b.texture, b.frame, b.frame1, sm, inl, {}, {}};
    for (int i = 0; i < kBuffers; ++i) sk.buf[static_cast<std::size_t>(i)] = b.buffers[i], sk.off[static_cast<std::size_t>(i)] = b.offsets[i];
    bool same = sl.last != VK_NULL_HANDLE && sl.last_key == sk;
    VkDescriptorSet set = sl.last;
    const bool keep = inl == UINT64_MAX;
    if (!same) {
        VkDescriptorSet found = VK_NULL_HANDLE;
        if (keep) {
            if (const auto it = kept_.find(sk); it != kept_.end()) found = it->second.set;
        } else if (const auto it = sl.made.find(sk); it != sl.made.end()) {
            found = it->second;
        }
        if (found != VK_NULL_HANDLE) {
            set = found, same = true;
            sl.last = set, sl.last_key = sk;
        }
    }
    if (!same && keep && (set = kept_set()) == VK_NULL_HANDLE) return false;
    if (!same && !keep) {
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = sl.more_used == 0 ? sl.sets : sl.more[sl.more_used - 1];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &set) != VK_SUCCESS) {  // (the slot's pool full: another one)
            if (sl.more_used == sl.more.size()) {
                const VkDescriptorPool p = make_pool();
                if (p == VK_NULL_HANDLE) {
                    std::fprintf(stderr, "[gpu-vk] out of descriptor sets in a slot\n");
                    return false;
                }
                sl.more.push_back(p);
            }
            ai.descriptorPool = sl.more[sl.more_used++];
            if (vkAllocateDescriptorSets(dev_, &ai, &set) != VK_SUCCESS) {
                std::fprintf(stderr, "[gpu-vk] out of descriptor sets in a slot\n");
                return false;
            }
        }
    }
    if (!same) {
        sl.last = set, sl.last_key = sk;
        std::array<VkDescriptorBufferInfo, kBuffers + 1> bi{};
        std::array<VkWriteDescriptorSet, kBuffers + 4> wr{};
        for (int i = 0; i <= kBuffers; ++i) {
            const auto u = static_cast<std::size_t>(i);
            if (i < kBuffers) {
                const VBuf* mb = b.buffers[i] != nullptr ? vbuf(b.buffers[i]) : dummy_;
                bi[u] = {mb->buf, b.buffers[i] != nullptr ? b.offsets[i] : 0, VK_WHOLE_SIZE};
            } else {
                bi[u] = inl != UINT64_MAX ? VkDescriptorBufferInfo{sl.ring->buf, inl, kInlineBytes} : VkDescriptorBufferInfo{dummy_->buf, 0, VK_WHOLE_SIZE};
            }
            auto& w = wr[u];
            w = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w.dstSet = set;
            w.dstBinding = i < kBuffers ? static_cast<std::uint32_t>(i) : kInlineBinding;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.pBufferInfo = &bi[u];
        }
        const VkDescriptorImageInfo ii{sampler(b.sampler), tex->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo fi{sampler(b.frame_sampler), fr->kind == ImageKind::Texture ? fr->view2d : fr->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo f1{sampler(b.frame1_sampler), fr1->kind == ImageKind::Texture ? fr1->view2d : fr1->view,
                                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo* infos[3] = {&ii, &fi, &f1};
        const std::uint32_t at[3] = {kTextureBinding, kFrameBinding, kFrame1Binding};
        for (int k = 0; k < 3; ++k) {
            auto& w = wr[static_cast<std::size_t>(kBuffers + 1 + k)];
            w = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w.dstSet = set;
            w.dstBinding = at[k];
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.pImageInfo = infos[k];
        }
        vkUpdateDescriptorSets(dev_, static_cast<std::uint32_t>(wr.size()), wr.data(), 0, nullptr);
        if (keep)
            kept_.emplace(sk, Kept{set, kept_pools_.back()});
        else
            sl.made.emplace(sk, set);
    }
    const bool gfx = point == VK_PIPELINE_BIND_POINT_GRAPHICS;
    if (!gfx || pipe != last_pipe_) vkCmdBindPipeline(cmd_, point, pipe);
    if (!gfx || set != last_set_) vkCmdBindDescriptorSets(cmd_, point, layout_, 0, 1, &set, 0, nullptr);
    const std::uint32_t pn = std::min(b.push_size, kPushBytes);
    if (pn != 0 && (!gfx || pn != last_push_n_ || std::memcmp(b.push, last_push_.data(), pn) != 0))
        vkCmdPushConstants(cmd_, layout_, VK_SHADER_STAGE_ALL, 0, pn, b.push);
    if (gfx) {
        last_pipe_ = pipe, last_set_ = set;
        if (pn != 0) std::memcpy(last_push_.data(), b.push, pn), last_push_n_ = pn;
    } else {
        last_set_ = VK_NULL_HANDLE, last_push_n_ = 0;  // (the compute bind point's set; the push constants are the layout's)
    }
    return true;
}

VkPipeline VkGpuDevice::compute(ShaderId cs) {
    const auto it = modules_.find(cs);
    if (it == modules_.end() || it->second.stage != ShaderStage::Compute) {
        std::fprintf(stderr, "[gpu-vk] compute shader %u: not in the table\n", static_cast<unsigned>(cs));
        return VK_NULL_HANDLE;
    }
    VkPipeline& p = it->second.compute;
    if (p != VK_NULL_HANDLE) return p;
    auto ci = vk_struct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    ci.stage = vk_struct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = it->second.module;
    ci.stage.pName = it->second.entry;
    ci.layout = layout_;
    if (vkCreateComputePipelines(dev_, cache_, 1, &ci, nullptr, &p) != VK_SUCCESS) {
        std::fprintf(stderr, "[gpu-vk] compute pipeline %u failed\n", static_cast<unsigned>(cs));
        p = VK_NULL_HANDLE;
    }
    return p;
}

VkPipeline VkGpuDevice::graphics(const PipeKey& key) {
    PipeKey k = key;
    k.depth_test = k.depth_write = 0;  // (dynamic state: Caps::dynamic_depth)
    k.pad[0] = rt_key_;                // (the rendering's formats: begin_rendering's)
    if (auto it = pipes_.find(k); it != pipes_.end()) return it->second;
    VkPipeline p = VK_NULL_HANDLE;
    const VkShaderModule vs = module(k.vs, ShaderStage::Vertex), fs = module(k.fs, ShaderStage::Fragment);
    if (vs == VK_NULL_HANDLE || fs == VK_NULL_HANDLE || k.vertex_layout > layouts_.size() || (k.provoking_last && !caps_.provoking_last) ||
        (k.reads_target && !caps_.dst_read)) {
        std::fprintf(stderr, "[gpu-vk] a pipeline this device cannot make (shaders %u, %u)\n", static_cast<unsigned>(k.vs), static_cast<unsigned>(k.fs));
        pipes_.emplace(k, p);
        return p;
    }
    VkPipelineShaderStageCreateInfo st[2];
    for (int i = 0; i < 2; ++i) {
        st[i] = vk_struct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
        st[i].stage = i == 0 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
        st[i].module = i == 0 ? vs : fs;
        st[i].pName = modules_.at(i == 0 ? k.vs : k.fs).entry;
    }
    auto vi = vk_struct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    VkVertexInputBindingDescription vb[2]{};
    std::array<VkVertexInputAttributeDescription, kVertexAttrs> va{};
    if (k.vertex_layout != 0) {
        static constexpr VkFormat kFmt[] = {VK_FORMAT_R32_SFLOAT,     VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
                                            VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R32_UINT,      VK_FORMAT_R32G32_UINT,      VK_FORMAT_R32G32B32A32_UINT};
        const VertexLayout& L = layouts_[k.vertex_layout - 1u];
        vb[0] = {0, L.stride, VK_VERTEX_INPUT_RATE_VERTEX};
        vb[1] = {1, L.stride1, L.instance1 != 0 ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
        const std::uint32_t n = std::min<std::uint32_t>(L.count, kVertexAttrs);
        for (std::uint32_t i = 0; i < n; ++i)
            va[i] = {L.attrs[i].location, L.stride1 != 0 && L.attrs[i].stream == 1 ? 1u : 0u, kFmt[static_cast<std::size_t>(L.attrs[i].format) & 7u],
                     L.attrs[i].offset};
        vi.vertexBindingDescriptionCount = L.stride1 != 0 ? 2 : 1;
        vi.pVertexBindingDescriptions = vb;
        vi.vertexAttributeDescriptionCount = n;
        vi.pVertexAttributeDescriptions = va.data();
    }
    auto ia = vk_struct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    static constexpr VkPrimitiveTopology kTopo[] = {VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
                                                    VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_POINT_LIST};
    ia.topology = kTopo[k.topology < 4 ? k.topology : 0];
    auto vp = vk_struct<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    vp.viewportCount = vp.scissorCount = 1;
    auto rs = vk_struct<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = k.cull == 1 ? VK_CULL_MODE_BACK_BIT : k.cull == 2 ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    if (k.bias != 0) rs.depthBiasEnable = VK_TRUE, rs.depthBiasConstantFactor = 2.0f, rs.depthBiasSlopeFactor = 1.5f;
    auto pv = vk_struct<VkPipelineRasterizationProvokingVertexStateCreateInfoEXT>(
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT);
    pv.provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
    if (k.provoking_last) rs.pNext = &pv;
    auto ms = vk_struct<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    auto ds = vk_struct<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable = k.depth_test != 0;
    ds.depthWriteEnable = k.depth_write != 0;
    ds.depthCompareOp = k.depth_test != 0 ? static_cast<VkCompareOp>(k.depth_test - 1) : VK_COMPARE_OP_ALWAYS;
    if (k.stencil != kStencilOff) {
        const bool inside = k.stencil == kStencilInside;
        VkStencilOpState so{};
        so.failOp = so.depthFailOp = VK_STENCIL_OP_KEEP;
        const bool mark = k.stencil == kStencilMark;
        so.passOp = inside ? VK_STENCIL_OP_KEEP : mark ? VK_STENCIL_OP_REPLACE : k.stencil == kStencilUp ? VK_STENCIL_OP_INCREMENT_AND_WRAP : VK_STENCIL_OP_DECREMENT_AND_WRAP;
        so.compareOp = inside ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_ALWAYS;  // (the start less than the counter)
        so.compareMask = 0xff;
        so.writeMask = inside ? 0 : 0xff;
        so.reference = mark ? kStencilStart + 1 : kStencilStart;
        ds.stencilTestEnable = VK_TRUE;
        ds.front = ds.back = so;
    }
    VkPipelineColorBlendAttachmentState att{};
    att.blendEnable = k.blend != 0;
    att.srcColorBlendFactor = static_cast<VkBlendFactor>(k.src);
    att.dstColorBlendFactor = static_cast<VkBlendFactor>(k.dst);
    att.colorBlendOp = static_cast<VkBlendOp>(k.blend_op);
    att.srcAlphaBlendFactor = static_cast<VkBlendFactor>(k.src_a);
    att.dstAlphaBlendFactor = static_cast<VkBlendFactor>(k.dst_a);
    att.alphaBlendOp = static_cast<VkBlendOp>(k.alpha_op != 0 ? k.alpha_op - 1 : k.blend_op);
    att.colorWriteMask = k.write_mask & 0xfu;
    auto cb = vk_struct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    cb.attachmentCount = 1;
    cb.pAttachments = &att;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT,          VK_DYNAMIC_STATE_SCISSOR,           VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                                  VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP};
    auto dy = vk_struct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dy.dynamicStateCount = static_cast<std::uint32_t>(std::size(dyn));
    dy.pDynamicStates = dyn;
    auto ri = vk_struct<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &kColorFormats[k.pad[0] & 3u];
    ri.depthAttachmentFormat = (k.pad[0] & kNoDepth) != 0 ? VK_FORMAT_UNDEFINED : kDepthFormat;
    if ((k.pad[0] & kJoined) != 0) {
        const auto& f = joined_[k.pad[0] & (kJoined - 1u)];
        ri.colorAttachmentCount = f[0] != VK_FORMAT_UNDEFINED ? 1 : 0;
        ri.pColorAttachmentFormats = &f[0];
        ri.depthAttachmentFormat = f[1];
        ri.stencilAttachmentFormat = f[2];
        cb.attachmentCount = ri.colorAttachmentCount;
    }
    auto gp = vk_struct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    gp.pNext = &ri;
    gp.stageCount = 2;
    gp.pStages = st;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dy;
    gp.layout = layout_;
    if (vkCreateGraphicsPipelines(dev_, cache_, 1, &gp, nullptr, &p) != VK_SUCCESS) {
        std::fprintf(stderr, "[gpu-vk] graphics pipeline failed\n");
        p = VK_NULL_HANDLE;
    }
    pipes_.emplace(k, p);
    return p;
}

void VkGpuDevice::dispatch(ShaderId cs, const Bindings& b, std::uint32_t gx, std::uint32_t gy, std::uint32_t gz) {
    if (bind(VK_PIPELINE_BIND_POINT_COMPUTE, compute(cs), b)) vkCmdDispatch(cmd_, gx, gy, gz);
}

void VkGpuDevice::barrier_compute_to_draw() {
    auto mb = vk_struct<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
    mb.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    mb.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_2_HOST_BIT;
    mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_HOST_READ_BIT;
    auto di = vk_struct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd_, &di);
}

void VkGpuDevice::begin_rendering(Image* mt, Image* md, const float* clear_rgba, const float* clear_depth) {
    VImg& t = *vimg(mt);
    target_ = &t;
    const VkImageLayout lay = t.fbset != VK_NULL_HANDLE ? att_layout_ : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_layout(t, lay);
    auto ca = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    ca.imageView = t.att != VK_NULL_HANDLE ? t.att : t.view;
    ca.imageLayout = lay;
    rt_key_ = static_cast<std::uint8_t>(format_index(t.kind) | (md == nullptr ? kNoDepth : 0));
    ca.loadOp = clear_rgba != nullptr ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (clear_rgba != nullptr) std::memcpy(ca.clearValue.color.float32, clear_rgba, 16);
    auto da = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    const bool stencil = md != nullptr && md->kind == ImageKind::DepthStencil;
    if (md != nullptr) {
        VImg& d = *vimg(md);
        const VkImageLayout dl = stencil ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        to_layout(d, dl);
        da.imageView = d.view;
        da.imageLayout = dl;
        da.loadOp = clear_depth != nullptr ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (clear_depth != nullptr) da.clearValue.depthStencil.depth = *clear_depth;
    }
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, {t.w, t.h}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    ri.pDepthAttachment = md != nullptr ? &da : nullptr;
    auto sa = da;
    if (stencil) {
        sa.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;  // (clear_stencil first, in each rendering)
        sa.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        ri.pStencilAttachment = &sa;
        rt_key_ = joined_key({kColorFormats[format_index(t.kind)], stencil_format_, stencil_format_});
    }
    vkCmdBeginRendering(cmd_, &ri);
    rendering_ = true;
    set_viewport(0.0f, 0.0f, static_cast<float>(t.w), static_cast<float>(t.h), 0.0f, 1.0f);
    set_scissor({0, 0, t.w, t.h});
}

bool VkGpuDevice::begin_depth(Image* map, std::uint32_t layer, const float* clear) {
    if (map == nullptr || (map->kind != ImageKind::DepthLayers && map->kind != ImageKind::Depth) || layer >= map->layers) return false;
    VImg& d = *vimg(map);
    const std::uint8_t key = joined_key({VK_FORMAT_UNDEFINED, kDepthFormat, VK_FORMAT_UNDEFINED});
    if (d.wrapped || key == 0) return false;
    d.layer_views.resize(d.layers, VK_NULL_HANDLE);
    if (d.layer_views[layer] == VK_NULL_HANDLE) {
        auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vci.image = d.image;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = kDepthFormat;
        vci.subresourceRange = {d.aspect, 0, 1, layer, 1};
        if (vkCreateImageView(dev_, &vci, nullptr, &d.layer_views[layer]) != VK_SUCCESS) {
            d.layer_views[layer] = VK_NULL_HANDLE;
            return false;
        }
    }
    to_layout(d, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    auto da = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    da.imageView = d.layer_views[layer];
    da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    da.loadOp = clear != nullptr ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (clear != nullptr) da.clearValue.depthStencil.depth = *clear;
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, {d.w, d.h}};
    ri.layerCount = 1;
    ri.pDepthAttachment = &da;
    vkCmdBeginRendering(cmd_, &ri);
    rt_key_ = key;
    target_ = nullptr;
    rendering_ = true;
    set_viewport(0.0f, 0.0f, static_cast<float>(d.w), static_cast<float>(d.h), 0.0f, 1.0f);
    set_scissor({0, 0, d.w, d.h});
    return true;
}

// A rendering's formats as rt_key_ says them, when they are not begin_rendering's own (0: too many of them)
std::uint8_t VkGpuDevice::joined_key(const std::array<VkFormat, 3>& f) {
    auto it = std::find(joined_.begin(), joined_.end(), f);
    if (it == joined_.end()) {
        if (joined_.size() >= kJoined) return 0;
        it = joined_.insert(joined_.end(), f);
    }
    return static_cast<std::uint8_t>(kJoined | (it - joined_.begin()));
}

void VkGpuDevice::clear_stencil(const Rect& area) {
    if (!has_stencil()) return;
    VkClearAttachment ca{};
    ca.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
    ca.clearValue.depthStencil.stencil = kStencilStart;
    const VkClearRect cr{{{area.x, area.y}, {area.w, area.h}}, 0, 1};
    vkCmdClearAttachments(cmd_, 1, &ca, 1, &cr);
}

bool VkGpuDevice::join_rendering(std::uint32_t colour, std::uint32_t depth, std::uint32_t stencil) {
    const std::uint8_t key = joined_key({static_cast<VkFormat>(colour), static_cast<VkFormat>(depth), static_cast<VkFormat>(stencil)});
    if (key == 0) return false;
    rt_key_ = key;
    target_ = nullptr;
    rendering_ = true;
    return true;
}

void VkGpuDevice::set_viewport(float x, float y, float w, float h, float zmin, float zmax) {
    const VkViewport v{x, y, w, h, zmin, zmax};
    vkCmdSetViewport(cmd_, 0, 1, &v);
}

void VkGpuDevice::set_scissor(Rect r) {
    const VkRect2D s{{r.x, r.y}, {r.w, r.h}};
    if (have_sc_ && std::memcmp(&s, &last_sc_, sizeof s) == 0) return;
    vkCmdSetScissor(cmd_, 0, 1, &s);
    have_sc_ = true, last_sc_ = s;
}

bool VkGpuDevice::before_draw(const PipeKey& k, const Bindings& b) {
    if (k.stencil != kStencilOff && !has_stencil()) return false;
    if (!bind(VK_PIPELINE_BIND_POINT_GRAPHICS, graphics(k), b)) return false;
    if (k.vertex_layout != 0) {
        const bool two = layouts_[k.vertex_layout - 1u].stride1 != 0;
        if (b.vertices == nullptr || (two && b.vertices1 == nullptr)) return false;
        const VkBuffer vb[2] = {vbuf(b.vertices)->buf, two ? vbuf(b.vertices1)->buf : VK_NULL_HANDLE};
        const VkDeviceSize vo[2] = {b.vertex_offset, b.vertex_offset1};
        const std::uint32_t n = two ? 2 : 1;
        if (n != last_vn_ || vb[0] != last_vb_[0] || vo[0] != last_vo_[0] || (two && (vb[1] != last_vb_[1] || vo[1] != last_vo_[1]))) {
            vkCmdBindVertexBuffers(cmd_, 0, n, vb, vo);
            last_vn_ = n, last_vb_ = {vb[0], vb[1]}, last_vo_ = {vo[0], vo[1]};
        }
    }
    if (const int d = k.depth_test | k.depth_write << 8; d != last_depth_) {  // (dynamic: Caps::dynamic_depth)
        vkCmdSetDepthTestEnable(cmd_, k.depth_test != 0 ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthWriteEnable(cmd_, k.depth_write != 0 ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthCompareOp(cmd_, k.depth_test != 0 ? static_cast<VkCompareOp>(k.depth_test - 1) : VK_COMPARE_OP_ALWAYS);
        last_depth_ = d;
    }
    if (k.reads_target) {
        if (target_ == nullptr || target_->fbset == VK_NULL_HANDLE) return false;
        auto mb = vk_struct<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);  // (after what was drawn before, pixel by pixel)
        mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_DEPENDENCY_BY_REGION_BIT, 1, &mb,
                             0, nullptr, 0, nullptr);
        if (target_->fbset != last_fbset_) {
            vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 1, 1, &target_->fbset, 0, nullptr);
            last_fbset_ = target_->fbset;
        }
    }
    set_blend_const(b.blend_const);
    return true;
}

// A draw past the end of its index buffer is refused: a Radeon RX 5000 can hang on one (index_range.h)
bool in_indices(const Buffer* ib, std::uint32_t first, std::uint32_t count) {
    if (index_range_ok(first, count, ib->size / 4)) return true;
    static std::atomic<std::uint32_t> shown{0};
    if (shown.fetch_add(1, std::memory_order_relaxed) < 8)
        std::fprintf(stderr, "[gpu] indexed draw refused: first %u count %u of %llu indices\n", first, count, static_cast<unsigned long long>(ib->size / 4));
    return false;
}

bool VkGpuDevice::draw(const PipeKey& k, const Bindings& b, std::uint32_t first, std::uint32_t count) {
    if (!before_draw(k, b)) return false;
    vkCmdDraw(cmd_, count, 1, first, 0);
    return true;
}

bool VkGpuDevice::draw_indexed(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase) {
    if (ib == nullptr || !in_indices(ib, first, count) || !before_draw(k, b)) return false;
    bind_index(vbuf(ib)->buf);
    vkCmdDrawIndexed(cmd_, count, 1, first, vbase, 0);
    return true;
}

bool VkGpuDevice::draw_instanced(const PipeKey& k, const Bindings& b, const Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                                 std::uint32_t first_inst, std::uint32_t ninst) {
    if ((ib != nullptr && !in_indices(ib, first, count)) || !before_draw(k, b)) return false;
    if (ib != nullptr) {
        bind_index(vbuf(ib)->buf);
        vkCmdDrawIndexed(cmd_, count, ninst, first, vbase, first_inst);
    } else {
        vkCmdDraw(cmd_, count, ninst, first, first_inst);
    }
    return true;
}

bool VkGpuDevice::draw_indirect(const PipeKey& k, const Bindings& b, const Buffer* cmds, std::uint64_t off, std::uint32_t n) {
    if (cmds == nullptr || !before_draw(k, b)) return false;
    // (one command a call: several in one need the multiDrawIndirect feature, which the game's device may not enable)
    for (std::uint32_t i = 0; i < n; ++i) vkCmdDrawIndirect(cmd_, vbuf(cmds)->buf, off + i * sizeof(VkDrawIndirectCommand), 1, sizeof(VkDrawIndirectCommand));
    return true;
}

}  // namespace

#ifndef RAC_GPU_VK_STANDALONE
GpuContext gpu_context_from_rac_vk(std::mutex* queue_mutex) {
    GpuContext c;
    c.instance = instance();
    c.physical = physical_device();
    c.device = device();
    c.queue_family = graphics_queue_family();
    c.queue = graphics_queue();
    c.queue_mutex = queue_mutex;
    c.local_read = has_local_read();
    c.anisotropy = has_anisotropy();
    c.provoking_vertex = false;  // (rac::vk does not turn VK_EXT_provoking_vertex on)
    return c;
}
#endif

std::unique_ptr<rac::gpu::Device> create_gpu_device(const GpuContext& c) {
    if (c.device == VK_NULL_HANDLE) return nullptr;
    return std::make_unique<VkGpuDevice>(c);
}

}  // namespace rac::vk
