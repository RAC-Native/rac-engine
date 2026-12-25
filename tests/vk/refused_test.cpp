// A submit the driver refuses (out of memory): tried once more, the frames go on; refused again, the drawing ends, said once by the
// hook, and nothing waits for ever, presents or submits after it. The refusal is made here: volk's vkQueueSubmit replaced.
//   refused_test <where: none|frame|part|flush|upload|upload_waited|read|timed> <once|always> <headless|window>
#include <rac/vk/vk_context.h>
#include <rac/vk/vk_safety.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace vk = rac::vk;

namespace {
PFN_vkQueueSubmit g_submit;
PFN_vkWaitForFences g_wait;
PFN_vkResetFences g_reset;
PFN_vkQueuePresentKHR g_present;
int g_refuse = 0;  // the submits still to refuse
int g_refused = 0, g_after = 0, g_presents = 0, g_hooks = 0, g_bad = 0;
bool g_ended = false;
std::string g_where;
std::set<VkFence> g_never;  // fences reset and not submitted since: a wait for one never ends

VKAPI_ATTR VkResult VKAPI_CALL submit(VkQueue q, uint32_t n, const VkSubmitInfo* si, VkFence f) {
    if (g_ended) ++g_after;
    if (g_refuse > 0) {
        --g_refuse, ++g_refused;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    g_never.erase(f);
    return g_submit(q, n, si, f);
}
VKAPI_ATTR VkResult VKAPI_CALL reset(VkDevice d, uint32_t n, const VkFence* f) {
    g_never.insert(f, f + n);
    return g_reset(d, n, f);
}
VKAPI_ATTR VkResult VKAPI_CALL wait(VkDevice d, uint32_t n, const VkFence* f, VkBool32 all, uint64_t ns) {
    for (uint32_t i = 0; i < n; ++i)
        if (g_never.count(f[i]) != 0) {
            std::printf("a wait for a fence no submit signals: it never ends\n");
            std::fflush(stdout);
            std::_Exit(1);
        }
    return g_wait(d, n, f, all, ns);
}
VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue q, const VkPresentInfoKHR* pi) {
    ++g_presents;
    if (g_ended) ++g_after;
    return g_present(q, pi);
}
void hook(const char* where) {
    ++g_hooks;
    g_ended = true;
    g_where = where;
}
void check(bool ok, const char* what) {
    if (!ok) ++g_bad, std::printf("BAD: %s\n", what);
}

const char* const* extensions(uint32_t* n) {
    static const char* const kNames[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
    *n = 2;
    return kNames;
}
bool surface(VkInstance i, void*, VkSurfaceKHR* s) {
    VkHeadlessSurfaceCreateInfoEXT ci{};
    ci.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
    const auto make = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(vkGetInstanceProcAddr(i, "vkCreateHeadlessSurfaceEXT"));
    return make != nullptr && make(i, &ci, nullptr, s) == VK_SUCCESS;
}
void size(void*, int* w, int* h) { *w = 64, *h = 48; }

bool has_headless_surface() {
    if (volkInitialize() != VK_SUCCESS) return false;
    uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> e(n);
    vkEnumerateInstanceExtensionProperties(nullptr, &n, e.data());
    for (const auto& x : e)
        if (std::strcmp(x.extensionName, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME) == 0) return true;
    return false;
}

void upload(vk::GpuImage& im, uint32_t colour) {
    uint32_t px[16 * 16];
    for (uint32_t& p : px) p = colour;
    vk::upload_image_2d(im, px, sizeof px);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const std::string where = argv[1];
    const bool always = std::strcmp(argv[2], "always") == 0, window = std::strcmp(argv[3], "window") == 0;
    if (window && !has_headless_surface()) return 77;
    vk::WindowSystem ws;
    ws.instance_extensions = extensions, ws.create_surface = surface, ws.framebuffer_size = size, ws.is_wayland = [] { return false; };
    vk::set_window_system(ws);
    vk::set_device_lost_hook(hook);
    int handle = 0;
    if (!(window ? vk::init_window(&handle, true) : vk::init(nullptr, true, true))) {
        std::printf("no Vulkan device here: %s\n", vk::init_failure_text().c_str());
        return 77;
    }
    g_submit = vkQueueSubmit, g_wait = vkWaitForFences, g_reset = vkResetFences, g_present = vkQueuePresentKHR;
    vkQueueSubmit = submit, vkWaitForFences = wait, vkResetFences = reset;
    if (window) vkQueuePresentKHR = present;

    vk::GpuImage im;
    check(vk::create_image(16, 16, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, im),
          "an image");
    vk::FencedRead fr;
    uint32_t back[16 * 16] = {};
    const auto refuse = [&](const char* here, int frame) {
        if (frame == 5 && where == here) g_refuse = always ? 1 << 30 : 1;
    };
    constexpr int kFrames = 12;
    for (int k = 0; k < kFrames; ++k) {
        const uint32_t colour = 0xff000000u | static_cast<uint32_t>(k + 1);
        upload(im, colour);
        refuse("upload_waited", k);
        if (k % 3 == 2) vk::wait_idle();  // (the batch submitted and waited for)
        upload(im, colour);
        refuse("upload", k);
        vk::begin_frame(64, 48, 0, 0, 0);
        refuse("part", k);
        vk::submit_split();
        refuse("flush", k);
        vk::flush_cmd();
        refuse("timed", k);
        vk::timed_submit([](VkCommandBuffer) {});
        refuse("read", k);
        if (vk::read_image_region_fenced(im, VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 16, 16, 4, fr)) {
            vk::read_fenced_take(fr, back);
            if (g_hooks == 0) check(back[0] == colour && back[255] == colour, "the picture uploaded this frame read back");
        }
        refuse("frame", k);
        vk::end_frame();
    }
    const bool ends = always && where != "none";
    check(g_refused == (where == "none" ? 0 : always ? 2 : 1), "a refused submit is tried once more, and no more than that");
    check(g_hooks == (ends ? 1 : 0), ends ? "the hook called once" : "the hook not called");
    check(!ends || g_where.rfind("refused: ", 0) == 0, "the hook told that it was refused");
    check(g_after == 0, "nothing submitted or presented after the end");
    if (window) check(ends ? g_presents == 5 : g_presents == kFrames, "a present for each frame shown");
    vk::read_fenced_free(fr);
    vk::destroy_image(im);
    vk::shutdown();
    std::printf("refused %s %s %s: %s\n", argv[1], argv[2], argv[3], g_bad == 0 ? "ok" : "BAD");
    return g_bad == 0 ? 0 : 1;
}
