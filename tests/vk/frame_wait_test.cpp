// The wait for the display before a frame's input is read (rac/platform/frame_wait.h, wait_frame): the ms from the input to its picture's
// showing with it and without, on a 60 Hz display made here. volk's functions are replaced: three images, one presented frame taken at
// each refresh, vkWaitForPresentKHR as the specification has it. The frames themselves are the driver's.
//   frame_wait_test
#include <rac/vk/frame_wait_display.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace vk = rac::vk;

namespace {
using Wait = rac::platform::FrameWait<vk::FrameWaitDisplay>;
constexpr double kRefresh = 1000.0 / 60.0;
constexpr int kImages = 3;

int g_bad = 0;
void check(bool ok, const char* what) {
    if (!ok) ++g_bad, std::printf("BAD: %s\n", what);
}

// ---- the display
struct Presented {
    uint64_t id;
    double input;
};
std::mutex g_m;
std::condition_variable g_cv;
std::deque<Presented> g_queue;
std::vector<double> g_latency;  // (from the input to the picture's showing)
uint64_t g_shown = 0;           // the last present shown
int g_held = 0;                 // the images presented or drawn into
bool g_on_screen = false, g_stop = false, g_hidden = false;
double g_input = 0.0;
int g_numbered = 0, g_waits = 0;
VkResult g_run_out = VK_TIMEOUT;  // (what a wait says when its time runs out: Mesa's X11 says VK_ERROR_DEVICE_LOST)
int g_lost = 0;                   // (the device-lost hook's calls)
const std::thread::id g_loop = std::this_thread::get_id();

void display() {
    double next = Wait::now();
    std::unique_lock<std::mutex> lock(g_m);
    while (!g_stop) {
        next += kRefresh;
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(next - Wait::now()));
        lock.lock();
        if (g_queue.empty() || g_hidden) continue;
        const Presented p = g_queue.front();
        g_queue.pop_front();
        if (g_on_screen) --g_held;
        g_on_screen = true;
        g_shown = std::max(g_shown, p.id);
        g_latency.push_back(Wait::now() - p.input);
        g_cv.notify_all();
    }
}
void forget() {  // (another swapchain)
    std::lock_guard<std::mutex> lock(g_m);
    g_queue.clear();
    g_held = 0;
    g_on_screen = false;
}

PFN_vkEnumerateDeviceExtensionProperties g_extensions;
PFN_vkGetPhysicalDeviceFeatures2 g_features;
PFN_vkCreateDevice g_create;
PFN_vkCreateSwapchainKHR g_swapchain;
PFN_vkAcquireNextImageKHR g_acquire;
PFN_vkQueuePresentKHR g_present;

// (the driver under the test has no present wait: said to be there, and kept from its vkCreateDevice)
VKAPI_ATTR VkResult VKAPI_CALL extensions(VkPhysicalDevice d, const char* layer, uint32_t* n, VkExtensionProperties* out) {
    uint32_t have = 0;
    g_extensions(d, layer, &have, nullptr);
    if (out == nullptr) return *n = have + 2, VK_SUCCESS;
    g_extensions(d, layer, &have, out);
    std::strcpy(out[have].extensionName, VK_KHR_PRESENT_ID_EXTENSION_NAME);
    std::strcpy(out[have + 1].extensionName, VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
    return *n = have + 2, VK_SUCCESS;
}
bool ours(VkStructureType t) {
    return t == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR || t == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
}
void unlink_ours(void* head) {
    for (auto* s = static_cast<VkBaseOutStructure*>(head); s != nullptr;) {
        if (s->pNext != nullptr && ours(s->pNext->sType)) s->pNext = s->pNext->pNext;
        else s = s->pNext;
    }
}
VKAPI_ATTR void VKAPI_CALL features(VkPhysicalDevice d, VkPhysicalDeviceFeatures2* f) {
    for (auto* s = static_cast<VkBaseOutStructure*>(f->pNext); s != nullptr; s = s->pNext) {
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR) reinterpret_cast<VkPhysicalDevicePresentIdFeaturesKHR*>(s)->presentId = VK_TRUE;
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR) reinterpret_cast<VkPhysicalDevicePresentWaitFeaturesKHR*>(s)->presentWait = VK_TRUE;
    }
    if (f->pNext == nullptr || !ours(static_cast<VkBaseOutStructure*>(f->pNext)->sType)) g_features(d, f);
}
VKAPI_ATTR VkResult VKAPI_CALL create(VkPhysicalDevice d, const VkDeviceCreateInfo* ci, const VkAllocationCallbacks* a, VkDevice* out) {
    std::vector<const char*> names;
    for (uint32_t i = 0; i < ci->enabledExtensionCount; ++i)
        if (std::strncmp(ci->ppEnabledExtensionNames[i], "VK_KHR_present_", 15) != 0) names.push_back(ci->ppEnabledExtensionNames[i]);
    VkDeviceCreateInfo c = *ci;
    c.enabledExtensionCount = static_cast<uint32_t>(names.size());
    c.ppEnabledExtensionNames = names.data();
    unlink_ours(&c);
    return g_create(d, &c, a, out);
}
VKAPI_ATTR VkResult VKAPI_CALL swapchain(VkDevice d, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* a, VkSwapchainKHR* out) {
    forget();
    return g_swapchain(d, ci, a, out);
}
VKAPI_ATTR VkResult VKAPI_CALL acquire(VkDevice d, VkSwapchainKHR s, uint64_t t, VkSemaphore sem, VkFence f, uint32_t* i) {
    {
        std::unique_lock<std::mutex> lock(g_m);
        g_cv.wait(lock, [] { return g_held < kImages || g_hidden; });
        ++g_held;
    }
    return g_acquire(d, s, t, sem, f, i);
}
VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue q, const VkPresentInfoKHR* pi) {
    uint64_t id = 0;
    for (auto* s = static_cast<const VkBaseInStructure*>(pi->pNext); s != nullptr; s = s->pNext)
        if (s->sType == VK_STRUCTURE_TYPE_PRESENT_ID_KHR) id = reinterpret_cast<const VkPresentIdKHR*>(s)->pPresentIds[0], ++g_numbered;
    VkPresentInfoKHR p = *pi;
    p.pNext = nullptr;
    const VkResult r = g_present(q, &p);
    std::lock_guard<std::mutex> lock(g_m);
    g_queue.push_back({id, g_input});
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL wait_present(VkDevice, VkSwapchainKHR, uint64_t id, uint64_t ns) {
    std::unique_lock<std::mutex> lock(g_m);
    g_waits += std::this_thread::get_id() == g_loop;  // (not the measure's thread, RAC9_LATENCY=1)
    return g_cv.wait_for(lock, std::chrono::nanoseconds(ns), [&] { return g_shown >= id; }) ? VK_SUCCESS : g_run_out;
}

const char* const* instance_extensions(uint32_t* n) {
    static const char* const kNames[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
    *n = 2;
    return kNames;
}
bool surface(VkInstance i, void*, VkSurfaceKHR* s) {
    // (the instance's functions are volk's by now, the device not yet made)
    g_extensions = vkEnumerateDeviceExtensionProperties, vkEnumerateDeviceExtensionProperties = extensions;
    g_features = vkGetPhysicalDeviceFeatures2, vkGetPhysicalDeviceFeatures2 = features;
    g_create = vkCreateDevice, vkCreateDevice = create;
    VkHeadlessSurfaceCreateInfoEXT ci{};
    ci.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
    const auto make = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(vkGetInstanceProcAddr(i, "vkCreateHeadlessSurfaceEXT"));
    return make != nullptr && make(i, &ci, nullptr, s) == VK_SUCCESS;
}
int g_w = 64;
void size(void*, int* w, int* h) { *w = g_w, *h = 48; }

bool has_headless_surface() {
    if (volkInitialize() != VK_SUCCESS) return false;
    uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> e(n);
    vkEnumerateInstanceExtensionProperties(nullptr, &n, e.data());
    return std::any_of(e.begin(), e.end(), [](const auto& x) { return std::strcmp(x.extensionName, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME) == 0; });
}

// `n` frames of a game's loop: its input, its picture, its present; the median ms from the input to the picture's showing
double frames(Wait* wait, int n, bool vsync = true) {
    for (int i = 0; i < n; ++i) {
        if (i == n / 3) {  // (the first ones fill the queue)
            std::lock_guard<std::mutex> lock(g_m);
            g_latency.clear();
        }
        if (wait != nullptr) wait->before_input(vsync, 60.0, 0.0, 0, 0);
        const double input = Wait::now();
        {
            std::lock_guard<std::mutex> lock(g_m);
            g_input = input;
        }
        vk::begin_frame(g_w, 48, 0.0f, 0.0f, 0.0f);
        if (wait != nullptr) wait->before_present(input);
        vk::end_frame();
        if (wait != nullptr) wait->after_present();
    }
    std::lock_guard<std::mutex> lock(g_m);
    std::vector<double> l = g_latency;
    if (l.empty()) return 0.0;
    std::sort(l.begin(), l.end());
    return l[l.size() / 2];
}
void show() {  // (the window seen again, the presents that waited gone but for the last)
    std::lock_guard<std::mutex> lock(g_m);
    g_hidden = false;
    while (g_queue.size() > 1) g_queue.pop_front(), --g_held;
}
}  // namespace

int main() {
    if (!has_headless_surface()) return std::printf("skipped: no VK_EXT_headless_surface\n"), 77;
    vk::WindowSystem ws;
    ws.instance_extensions = instance_extensions, ws.create_surface = surface, ws.framebuffer_size = size, ws.is_wayland = [] { return false; };
    vk::set_window_system(ws);
    if (!vk::init_window(&g_w, true)) return std::printf("no Vulkan device here: %s\n", vk::init_failure_text().c_str()), 77;
    g_swapchain = vkCreateSwapchainKHR, vkCreateSwapchainKHR = swapchain;
    g_acquire = vkAcquireNextImageKHR, vkAcquireNextImageKHR = acquire;
    g_present = vkQueuePresentKHR, vkQueuePresentKHR = present;
    vkWaitForPresentKHR = wait_present;
    std::thread screen(display);

    const double before = frames(nullptr, 90);
    check(g_numbered == 0 && g_waits == 0, "a game that does not ask: its presents as before");
    check(before > 2.5 * kRefresh, "without the wait the queue is full");
    Wait wait("RAC9_");
    const double after = frames(&wait, 90);
    check(wait.queued() == 1, "one frame in the queue at 60 Hz");
    check(after < 1.5 * kRefresh, "with it the picture is shown at the next refresh");
    g_w = 80;  // (the window's size: another swapchain, whose presents alone are waited for)
    const double resized = frames(&wait, 60);
    check(resized < 1.5 * kRefresh, "the same after the window's size changed");
    std::printf("from the input to its picture shown, 60 Hz: %.1f ms without the wait, %.1f with it, %.1f in another swapchain\n", before, after, resized);

    {
        std::lock_guard<std::mutex> lock(g_m);
        g_hidden = true;
    }
    double t = Wait::now();
    frames(&wait, 30);
    check(Wait::now() - t < 300.0, "a window that shows nothing: one wait of 100 ms, not one a frame");
    show();
    check(frames(&wait, 60) < 1.5 * kRefresh, "shown again: waited for again");

    vk::set_device_lost_hook([](const char*) { ++g_lost; });
    {
        std::lock_guard<std::mutex> lock(g_m);
        g_hidden = true, g_run_out = VK_ERROR_DEVICE_LOST;
    }
    t = Wait::now();
    frames(&wait, 30);
    check(g_lost == 0, "Mesa's X11, a window that shows nothing: the device is not lost");
    check(Wait::now() - t < 300.0, "and one wait of 100 ms");
    show();
    check(frames(&wait, 60) < 1.5 * kRefresh, "shown again, the same");
    vk::set_present_feedback(true);
    std::vector<std::chrono::steady_clock::time_point> times;
    for (int i = 0; i < 30; ++i) {
        frames(&wait, 1);
        vk::poll_presents();
        vk::take_present_times(times);
    }
    check(times.size() >= 27, "each present's time told there, none forgotten");
    vk::set_present_feedback(false);
    g_run_out = VK_TIMEOUT;

    vk::set_vsync(false);
    frames(&wait, 2, false);
    if (vk::limits_queue()) std::printf("(this driver has FIFO alone: V-Sync off not tried)\n");
    const int waits = g_waits;
    frames(&wait, 5, false);
    check(g_waits == waits && wait.queued() == 0, "V-Sync off: no wait");

    {
        std::lock_guard<std::mutex> lock(g_m);
        g_stop = g_hidden = true;
    }
    screen.join();
    vk::shutdown();
    std::printf("frame_wait_test: %s\n", g_bad == 0 ? "ok" : "FAILED");
    return g_bad != 0;
}
