// tests/facade/gpu_device_null.cpp: rac/facade/gpu_device.h (a sketch) compiled with a device that records its calls, and a
// small renderer on it drawing two views of one target (split screen, DESIGN.md 12.3), its calls checked. run.sh builds it.
#include <rac/facade/gpu_device.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {
struct NBuffer : rac::gpu::Buffer {
    std::vector<std::uint8_t> mem;
};
struct NImage : rac::gpu::Image {};

class NullDevice final : public rac::gpu::Device {
public:
    std::vector<std::string> log;
    bool init(const rac::gpu::ShaderTable& t, int slots, std::string& error) override {
        if (slots < 1 || slots > rac::gpu::kMaxSlots) return error = "slots", false;
        log.push_back("init " + std::to_string(t.count) + " shaders");
        return true;
    }
    const rac::gpu::Caps& caps() const override { return caps_; }
    const char* tag() const override { return "gpu-null"; }
    rac::gpu::Buffer* make_buffer(rac::gpu::BufferKind k, std::uint64_t size) override {
        auto* b = new NBuffer;
        b->mem.resize(size);
        b->ptr = b->mem.data();
        b->size = size;
        b->kind = k;
        return b;
    }
    void destroy(rac::gpu::Buffer* b) override { delete static_cast<NBuffer*>(b); }
    rac::gpu::Image* make_image(rac::gpu::ImageKind k, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) override {
        auto* im = new NImage;
        im->kind = k, im->w = w, im->h = h, im->layers = layers, im->mips = mips;
        return im;
    }
    void destroy(rac::gpu::Image* im) override { delete static_cast<NImage*>(im); }
    rac::gpu::Image* wrap_image(rac::gpu::ImageKind k, std::uint32_t w, std::uint32_t h, const void*) override { return make_image(k, w, h, 1, 1); }
    const void* picture(rac::gpu::Image* im) override { return im; }
    void wait_slot(int s) override { log.push_back("wait " + std::to_string(s)); }
    void begin_slot(int s) override { log.push_back("begin " + std::to_string(s)); }
    std::uint64_t submit_slot(int s) override { return log.push_back("submit " + std::to_string(s)), 0; }
    void wait_idle() override {}
    void begin_external(const void*, int, bool) override {}
    void end_external() override {}
    void upload_image(rac::gpu::Image*, std::uint32_t, std::uint32_t, const rac::gpu::Buffer*, std::uint64_t) override { log.push_back("upload"); }
    void upload_rect(rac::gpu::Image*, rac::gpu::Rect, const rac::gpu::Buffer*, std::uint64_t) override {}
    void clear_image(rac::gpu::Image*, const float*) override {}
    void clear_depth(rac::gpu::Image*, float) override {}
    void copy_regions(rac::gpu::Image*, rac::gpu::Image*, const rac::gpu::CopyRegion*, std::uint32_t) override {}
    void blit_image(rac::gpu::Image*, rac::gpu::Rect, rac::gpu::Image*, rac::gpu::Rect, bool) override {}
    void read_image(rac::gpu::Image*, rac::gpu::Buffer*, std::uint64_t) override {}
    void read_rect(rac::gpu::Image*, rac::gpu::Rect, rac::gpu::Buffer*, std::uint64_t) override {}
    void sample(rac::gpu::Image*) override { log.push_back("sample"); }
    void dispatch(rac::gpu::ShaderId, const rac::gpu::Bindings&, std::uint32_t, std::uint32_t, std::uint32_t) override {}
    void barrier_compute_to_draw() override {}
    void begin_rendering(rac::gpu::Image*, rac::gpu::Image* d, const float* c, const float*) override {
        log.push_back(std::string("rendering") + (d ? " +depth" : "") + (c ? " cleared" : ""));
    }
    void end_rendering() override { log.push_back("end rendering"); }
    void set_viewport(float x, float y, float w, float h, float, float) override {
        char b[64];
        std::snprintf(b, sizeof b, "viewport %g %g %g %g", x, y, w, h);
        log.push_back(b);
    }
    void set_scissor(rac::gpu::Rect) override {}
    bool draw(const rac::gpu::PipeKey& k, const rac::gpu::Bindings& b, std::uint32_t, std::uint32_t n) override {
        log.push_back("draw vs " + std::to_string(k.vs) + " fs " + std::to_string(k.fs) + " n " + std::to_string(n) + " push " + std::to_string(b.push_size));
        return true;
    }
    bool draw_indexed(const rac::gpu::PipeKey&, const rac::gpu::Bindings&, const rac::gpu::Buffer*, std::uint32_t, std::uint32_t, std::int32_t) override {
        return true;
    }

private:
    rac::gpu::Caps caps_;
};

// a shared renderer's shape: one target, a view per player (ViewId 0 .. n - 1: online-n0's view v of player v)
void draw_views(rac::gpu::Device& d, rac::gpu::Image* target, rac::gpu::Image* depth, rac::gpu::Image* tex, int views, int slot) {
    d.wait_slot(slot);
    d.begin_slot(slot);
    const float black[4] = {0, 0, 0, 1}, far = 0.0f;
    d.begin_rendering(target, depth, black, &far);
    for (int v = 0; v < views; ++v) {
        const float w = static_cast<float>(target->w) / static_cast<float>(views);
        d.set_viewport(w * static_cast<float>(v), 0, w, static_cast<float>(target->h), 0.0f, 1.0f);
        d.set_scissor({static_cast<std::int32_t>(w * static_cast<float>(v)), 0, static_cast<std::uint32_t>(w), target->h});
        rac::gpu::PipeKey k;
        k.vs = 1, k.fs = 2, k.depth_test = 7 + 1, k.depth_write = 1;
        rac::gpu::Bindings b;
        b.texture = tex;
        b.push_size = 64;
        d.draw(k, b, 0, 36);
    }
    d.end_rendering();
    d.sample(target);
    d.submit_slot(slot);
}
}  // namespace

int main() {
    NullDevice d;
    std::string err;
    const rac::gpu::ShaderBlob blobs[2] = {{1, rac::gpu::ShaderStage::Vertex, nullptr, 0, "main"}, {2, rac::gpu::ShaderStage::Fragment, nullptr, 0, "main"}};
    if (!d.init({blobs, 2}, 3, err)) return 1;
    auto* t = d.make_image(rac::gpu::ImageKind::Target, 1280, 720, 1, 1);
    auto* z = d.make_image(rac::gpu::ImageKind::Depth, 1280, 720, 1, 1);
    auto* tex = d.make_image(rac::gpu::ImageKind::Texture, 256, 256, 4, 9);
    auto* stage = d.make_buffer(rac::gpu::BufferKind::Staging, 256 * 256 * 4);
    d.upload_image(tex, 0, 0, stage, 0);
    draw_views(d, t, z, tex, 2, 0);
    const std::vector<std::string> want = {"init 2 shaders", "upload", "wait 0", "begin 0", "rendering +depth cleared", "viewport 0 0 640 720",
                                           "draw vs 1 fs 2 n 36 push 64", "viewport 640 0 640 720", "draw vs 1 fs 2 n 36 push 64",
                                           "end rendering", "sample", "submit 0"};
    const bool ok = d.log == want;
    for (const auto& l : d.log) std::printf("  %s\n", l.c_str());
    d.destroy(stage), d.destroy(tex), d.destroy(z), d.destroy(t);
    std::printf("gpu_device sketch: %s\n", ok ? "the calls as expected" : "DIFFERENT calls");
    return ok ? 0 : 1;
}
