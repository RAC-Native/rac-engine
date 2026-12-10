// tests/gpu_vk/selftest.cpp: rac::vk's rac::gpu::Device (rac/vk/gpu_vk_device.h) on a headless Vulkan 1.3 device, after
// Deadlocked's --mrp-selftest (deadlocked-native-game 8fb60ae src/render/mrp/mrp_selftest.cpp: its checks 1-3), plus the
// facade's own: the inline data, two views by viewport, a frame sampled, a blit and a rectangle read back.
// selftest <dir of test.{comp,vert,frag}.spv> [<GPU index>]; run.sh builds and runs it on every GPU.
#include <rac/vk/gpu_vk_device.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

using namespace rac::gpu;

namespace {

int g_failed = 0;
void check(bool ok, const char* what) {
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
std::uint32_t pixel(const Buffer* rb, std::uint32_t w, std::uint32_t x, std::uint32_t y) {
    std::uint32_t v;
    std::memcpy(&v, rb->ptr + (y * w + x) * 4, 4);
    return v;
}
std::vector<char> load(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

struct Headless {
    rac::vk::GpuContext c;
    std::mutex m;
    std::string name;
    bool init(int want, std::string& error) {
        if (volkInitialize() != VK_SUCCESS) return error = "no Vulkan loader", false;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "rac-engine gpu selftest", 0, nullptr, 0, VK_API_VERSION_1_3};
        VkInstanceCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ici.pApplicationInfo = &app;
        if (vkCreateInstance(&ici, nullptr, &c.instance) != VK_SUCCESS) return error = "vkCreateInstance failed", false;
        volkLoadInstance(c.instance);
        std::uint32_t n = 0;
        vkEnumeratePhysicalDevices(c.instance, &n, nullptr);
        std::vector<VkPhysicalDevice> pds(n);
        vkEnumeratePhysicalDevices(c.instance, &n, pds.data());
        if (want < 0 || want >= static_cast<int>(n)) return error = "no GPU " + std::to_string(want) + " (" + std::to_string(n) + ")", false;
        c.physical = pds[static_cast<std::size_t>(want)];
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(c.physical, &props);
        name = props.deviceName;
        if (props.apiVersion < VK_API_VERSION_1_3) return error = name + ": not Vulkan 1.3", false;
        std::uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(c.physical, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(c.physical, &qn, qf.data());
        for (c.queue_family = 0; c.queue_family < qn && !(qf[c.queue_family].queueFlags & VK_QUEUE_GRAPHICS_BIT); ++c.queue_family) {}
        std::uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(c.physical, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> ex(en);
        vkEnumerateDeviceExtensionProperties(c.physical, nullptr, &en, ex.data());
        auto has = [&](const char* e) {
            for (auto& x : ex)
                if (std::strcmp(x.extensionName, e) == 0) return true;
            return false;
        };
        std::vector<const char*> dexts;
        VkPhysicalDeviceVulkan13Features f13{};
        f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        f13.dynamicRendering = f13.synchronization2 = VK_TRUE;
        VkPhysicalDeviceDynamicRenderingLocalReadFeaturesKHR lr{};
        lr.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES_KHR;
        VkPhysicalDeviceProvokingVertexFeaturesEXT pv{};
        pv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT;
        void** tail = &f13.pNext;
        if (has(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME)) {
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &lr, {}};
            vkGetPhysicalDeviceFeatures2(c.physical, &f2);
            if (lr.dynamicRenderingLocalRead) dexts.push_back(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME), *tail = &lr, tail = &lr.pNext, c.local_read = true;
        }
        if (has(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME)) {
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &pv, {}};
            vkGetPhysicalDeviceFeatures2(c.physical, &f2);
            pv.transformFeedbackPreservesProvokingVertex = VK_FALSE;
            if (pv.provokingVertexLast) dexts.push_back(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME), *tail = &pv, tail = &pv.pNext, c.provoking_vertex = true;
        }
        const float pri = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, c.queue_family, 1, &pri};
        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.pNext = &f13;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<std::uint32_t>(dexts.size());
        dci.ppEnabledExtensionNames = dexts.data();
        if (vkCreateDevice(c.physical, &dci, nullptr, &c.device) != VK_SUCCESS) return error = name + ": vkCreateDevice failed", false;
        volkLoadDevice(c.device);
        vkGetDeviceQueue(c.device, c.queue_family, 0, &c.queue);
        c.queue_mutex = &m;
        return true;
    }
    ~Headless() {
        if (c.device) vkDestroyDevice(c.device, nullptr);
        if (c.instance) vkDestroyInstance(c.instance, nullptr);
    }
};

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : ".";
    Headless vk;
    std::string error;
    if (!vk.init(argc > 2 ? std::atoi(argv[2]) : 0, error)) {
        std::printf("[gpu-selftest] no Vulkan device: %s\n", error.c_str());
        return 2;
    }
    std::printf("[gpu-selftest] on %s (local read %d, provoking vertex %d)\n", vk.name.c_str(), vk.c.local_read, vk.c.provoking_vertex);
    const std::vector<char> comp = load(dir + "/test.comp.spv"), vert = load(dir + "/test.vert.spv"), frag = load(dir + "/test.frag.spv");
    const ShaderBlob blobs[] = {{10, ShaderStage::Compute, comp.data(), comp.size(), "main"},
                                {20, ShaderStage::Vertex, vert.data(), vert.size(), "main"},
                                {30, ShaderStage::Fragment, frag.data(), frag.size(), "main"}};
    {
        auto dev = rac::vk::create_gpu_device(vk.c);
        if (!dev || !dev->init({blobs, 3}, 2, error)) {
            std::printf("[gpu-selftest] the device: %s\n", error.c_str());
            return 1;
        }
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
        Image* small = dev->make_image(ImageKind::Picture, W / 2, W / 2, 1, 1);
        Image* depth = dev->make_image(ImageKind::Depth, W, W, 1, 1);
        Image* tex = dev->make_image(ImageKind::Texture, 4, 4, 2, 3);
        auto* f = reinterpret_cast<float*>(in->ptr);
        for (std::uint32_t i = 0; i < n; ++i) f[i] = static_cast<float>(i) - 300.0f;
        const Vertex v[] = {
            {{-1, -1, 0.5f, 1}, {1, 0, 0, 1}, {}},  {{1, -1, 0.5f, 1}, {1, 0, 0, 1}, {}},  {{-1, 1, 0.5f, 1}, {1, 0, 0, 1}, {}},   // red, top-left half
            {{-1, -1, 0.75f, 1}, {0, 1, 0, 1}, {}}, {{3, -1, 0.75f, 1}, {0, 1, 0, 1}, {}}, {{-1, 3, 0.75f, 1}, {0, 1, 0, 1}, {}},  // green, all
            {{-1, -1, 0.5f, 1}, {1, 1, 1, 1}, {0, 0, 0, 0}}, {{3, -1, 0.5f, 1}, {1, 1, 1, 1}, {2, 0, 0, 0}}, {{-1, 3, 0.5f, 1}, {1, 1, 1, 1}, {0, 2, 0, 0}},
        };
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
        const float inline_colours[2][4] = {{0, 0, 1, 1}, {1, 1, 0, 1}};  // blue, yellow

        dev->begin_slot(0);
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
        dev->read_image(target, rb[0], 0);
        dev->read_image(depth, rb[1], 0);
        dev->read_image(target2, rb[2], 0);
        dev->read_image(target3, rb[3], 0);
        dev->read_image(target4, rb[4], 0);
        dev->read_rect(target3, {W / 2, 8, 4, 4}, rb[5], 0);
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
        std::printf("[gpu-selftest]   pixels %08x %08x | %08x | %08x %08x | %08x %08x\n", pixel(rb[0], W, 10, 10), pixel(rb[0], W, 54, 54), pixel(rb[2], W, 32, 32),
                    pixel(rb[3], W, 10, 32), pixel(rb[3], W, 50, 32), pixel(rb[4], W, 10, 32), pixel(rb[4], W, 50, 32));
        for (Buffer* x : {in, out, verts, staging, rb[0], rb[1], rb[2], rb[3], rb[4], rb[5]}) dev->destroy(x);
        for (Image* x : {target, target2, target3, target4, small, depth, tex}) dev->destroy(x);
    }
    std::printf("[gpu-selftest] %s: %s\n", vk.name.c_str(), g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
