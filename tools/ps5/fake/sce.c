// tools/ps5/fake/sce.c: the console's functions that ps5_game.cpp, ps5_glfw.c, ps5_triggers.c and miniaudio.h call, on Linux.
// The driver of Vulkan is the computer's (by its loader), VK_KHR_display's one display a window of X11 (Xvfb's will do).
//   PS5_FAKE_PAD=<reads>:<buttons>,...   what the pad has pressed from its nth reading on (one a frame): names joined by +, "-" none
//   PS5_FAKE_SIZE=<w>x<h>                the display (640x360)
// sceSystemServiceLoadExec writes what it was asked for in /app0/next.txt and ends the program: run.py's to look at.
#define VK_USE_PLATFORM_XCB_KHR 1
#define VK_USE_PLATFORM_DISPLAY_KHR 1
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <xcb/xcb.h>

// ---- the system ----
int sceUserServiceInitialize(const void *p) { return (void)p, 0; }
int sceUserServiceGetInitialUser(int *user) { return *user = 0x10000001, 0; }
int sceUserServiceGetForegroundUser(int *user) { return *user = 0x10000001, 0; }
int sceSystemServiceHideSplashScreen(void) { return 0; }
int sceSystemServiceLoadExec(const char *path, const char *const *argv)
{
    char s[1024];
    int n = snprintf(s, sizeof s, "%s", path);
    for (int i = 0; argv != NULL && argv[i] != NULL; ++i) n += snprintf(s + n, sizeof s - (size_t)n, " %s", argv[i]);
    n += snprintf(s + n, sizeof s - (size_t)n, "\n");
    const int fd = open("/app0/next.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) (void)!write(fd, s, (size_t)n), close(fd);
    _exit(0);
}

_Noreturn void rac_ps5_leave(int status);  // (ps5_game.cpp's; the games' _Exit)
__attribute__((weak)) _Noreturn void rac_ps5_leave(int status) { _exit(status); }
_Noreturn void __wrap__Exit(int status) { rac_ps5_leave(status); }

// ---- a thread's end: the destructors of its own variables, as the payload SDK's C library runs them (a pthread key's) ----
struct Own {
    void (*destroy)(void *);
    void *object;
    struct Own *before;
};
static pthread_key_t g_own;
static void own_end(void *p)
{
    for (struct Own *o = p; o != NULL;) {
        struct Own *const before = o->before;
        o->destroy(o->object);
        free(o);
        o = before;
    }
}
static void own_start(void) { pthread_key_create(&g_own, own_end); }
int __cxa_thread_atexit_impl(void (*destroy)(void *), void *object, void *unused)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    (void)unused;
    pthread_once(&once, own_start);
    struct Own *const o = malloc(sizeof *o);
    if (o == NULL) return -1;
    *o = (struct Own){destroy, object, pthread_getspecific(g_own)};
    return pthread_setspecific(g_own, o);
}

// ---- the pad ----
static unsigned pressed(void)
{
    static const struct { const char *name; unsigned bit; } kNames[] = {{"cross", 0x4000}, {"circle", 0x2000}, {"square", 0x8000}, {"triangle", 0x1000},
        {"l1", 0x400}, {"r1", 0x800}, {"l2", 0x100}, {"r2", 0x200}, {"options", 8}, {"touch", 0x100000}, {"l3", 2}, {"r3", 4},
        {"up", 0x10}, {"right", 0x20}, {"down", 0x40}, {"left", 0x80}};
    static long reads;
    static unsigned now;
    static const char *next;
    if (reads++ == 0) next = getenv("PS5_FAKE_PAD");
    while (next != NULL && *next != 0) {
        char *end;
        const long at = strtol(next, &end, 10);
        if (*end != ':' || at > reads) break;
        now = 0;
        for (next = end + 1; *next != 0 && *next != ',';) {
            const size_t n = strcspn(next, "+,");
            for (size_t i = 0; i < sizeof kNames / sizeof kNames[0]; ++i)
                if (strlen(kNames[i].name) == n && strncmp(kNames[i].name, next, n) == 0) now |= kNames[i].bit;
            next += n;
            if (*next == '+') ++next;
        }
        if (*next == ',') ++next;
    }
    return now;
}
int scePadInit(void) { return 0; }
int scePadOpen(int user, int type, int index, const void *p) { return (void)user, (void)type, (void)index, (void)p, 0x100; }
int scePadGetHandle(int user, int type, int index) { return (void)user, (void)type, (void)index, 0x100; }
int scePadReadState(int handle, void *data)
{
    (void)handle;
    unsigned char *const d = data;
    const unsigned b = pressed();
    memset(d, 0, 120);
    memcpy(d, &b, sizeof b);
    memset(d + 4, 128, 4);
    d[8] = b & 0x100 ? 255 : 0, d[9] = b & 0x200 ? 255 : 0;
    d[76] = 1;
    return 0;
}
int scePadSetVibrationMode(int h, int m) { return (void)h, (void)m, 0; }
int scePadSetVibration(int h, const void *p) { return (void)h, (void)p, 0; }
int scePadSetTriggerEffect(int h, const void *p) { return (void)h, (void)p, 0; }
int scePadSetLightBar(int h, const void *p) { return (void)h, (void)p, 0; }
int scePadResetLightBar(int h) { return (void)h, 0; }
int scePadClose(int h) { return (void)h, 0; }

// ---- the sound: as long as it lasts, not heard ----
static unsigned g_frames = 512, g_rate = 48000;
int sceAudioOutInit(void) { return 0; }
int sceAudioOutOpen(int user, int type, int index, unsigned frames, unsigned rate, unsigned format)
{
    (void)user, (void)type, (void)index, (void)format;
    return g_frames = frames, g_rate = rate, 1;
}
int sceAudioOutOutput(int handle, const void *samples)
{
    (void)handle, (void)samples;
    const struct timespec t = {0, (long)(g_frames * 1000000000ull / g_rate)};
    nanosleep(&t, NULL);
    return 0;
}
int sceAudioOutSetVolume(int h, int c, const int *v) { return (void)h, (void)c, (void)v, 0; }
int sceAudioOutClose(int h) { return (void)h, 0; }

// ---- Vulkan ----
#if defined(FAKE_NO_WRAPS)  // (a layer that leaves these alone)
#define __real_dlopen dlopen
#define __real_dlsym dlsym
#endif
void *__real_dlopen(const char *name, int mode);
void *__real_dlsym(void *library, const char *name);
static PFN_vkGetInstanceProcAddr g_get;
static VkInstance g_instance;
static uint32_t g_width = 640, g_height = 360;

static VKAPI_ATTR VkResult VKAPI_CALL extensions(const char *layer, uint32_t *n, VkExtensionProperties *to)
{
    const PFN_vkEnumerateInstanceExtensionProperties real = (PFN_vkEnumerateInstanceExtensionProperties)g_get(NULL, "vkEnumerateInstanceExtensionProperties");
    if (layer != NULL) return real(layer, n, to);
    uint32_t have = 0, out = 0;
    real(NULL, &have, NULL);
    VkExtensionProperties *const all = calloc(have + 1, sizeof *all);
    real(NULL, &have, all);
    // (the display's in place of the windows')
    for (uint32_t i = 0; i < have; ++i)
        if (strstr(all[i].extensionName, "xcb") == NULL && strstr(all[i].extensionName, "xlib") == NULL && strstr(all[i].extensionName, "wayland") == NULL) all[out++] = all[i];
    all[out] = (VkExtensionProperties){VK_KHR_DISPLAY_EXTENSION_NAME, 23}, ++out;
    VkResult r = VK_SUCCESS;
    if (to != NULL) {
        if (*n < out) out = *n, r = VK_INCOMPLETE;
        memcpy(to, all, out * sizeof *to);
    }
    *n = out;
    free(all);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *info, const VkAllocationCallbacks *a, VkInstance *to)
{
    VkInstanceCreateInfo mine = *info;
    const char **const names = calloc(info->enabledExtensionCount + 1, sizeof *names);
    for (uint32_t i = 0; i < info->enabledExtensionCount; ++i)
        names[i] = strcmp(info->ppEnabledExtensionNames[i], VK_KHR_DISPLAY_EXTENSION_NAME) == 0 ? VK_KHR_XCB_SURFACE_EXTENSION_NAME : info->ppEnabledExtensionNames[i];
    mine.ppEnabledExtensionNames = names;
    const VkResult r = ((PFN_vkCreateInstance)g_get(NULL, "vkCreateInstance"))(&mine, a, to);
    if (r == VK_SUCCESS) g_instance = *to;
    free(names);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL displays(VkPhysicalDevice gpu, uint32_t *n, VkDisplayPropertiesKHR *to)
{
    (void)gpu;
    if (to != NULL && *n > 0) *to = (VkDisplayPropertiesKHR){.display = (VkDisplayKHR)1, .displayName = "TV", .physicalResolution = {g_width, g_height}, .supportedTransforms = 1};
    return *n = 1, VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL modes(VkPhysicalDevice gpu, VkDisplayKHR d, uint32_t *n, VkDisplayModePropertiesKHR *to)
{
    (void)gpu, (void)d;
    if (to != NULL && *n > 0) *to = (VkDisplayModePropertiesKHR){(VkDisplayModeKHR)1, {{g_width, g_height}, 59940}};
    return *n = 1, VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL surface(VkInstance instance, const VkDisplaySurfaceCreateInfoKHR *info, const VkAllocationCallbacks *a, VkSurfaceKHR *to)
{
    (void)info;
    xcb_connection_t *const c = xcb_connect(NULL, NULL);
    if (xcb_connection_has_error(c)) return fprintf(stderr, "[fake] no X11 display\n"), VK_ERROR_INITIALIZATION_FAILED;
    const xcb_screen_t *const s = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    const xcb_window_t w = xcb_generate_id(c);
    xcb_create_window(c, XCB_COPY_FROM_PARENT, w, s->root, 0, 0, (uint16_t)g_width, (uint16_t)g_height, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, s->root_visual, 0, NULL);
    xcb_map_window(c, w);
    xcb_flush(c);
    const VkXcbSurfaceCreateInfoKHR x = {.sType = VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR, .connection = c, .window = w};
    return ((PFN_vkCreateXcbSurfaceKHR)g_get(instance, "vkCreateXcbSurfaceKHR"))(instance, &x, a, to);
}
static void start(void)
{
    void *const l = __real_dlopen("libvulkan.so.1", RTLD_NOW);
    if (l != NULL) g_get = (PFN_vkGetInstanceProcAddr)__real_dlsym(l, "vkGetInstanceProcAddr");
    else fprintf(stderr, "[fake] %s\n", dlerror());
    const char *const size = getenv("PS5_FAKE_SIZE");
    if (size != NULL) sscanf(size, "%ux%u", &g_width, &g_height);
}
PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char *name)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, start);
    if (g_get == NULL) return NULL;
#define MINE(n, f) \
    if (strcmp(name, #n) == 0) return (PFN_vkVoidFunction)f
    MINE(vkGetInstanceProcAddr, vk_icdGetInstanceProcAddr);
    MINE(vkEnumerateInstanceExtensionProperties, extensions);
    MINE(vkCreateInstance, create_instance);
    MINE(vkGetPhysicalDeviceDisplayPropertiesKHR, displays);
    MINE(vkGetDisplayModePropertiesKHR, modes);
    MINE(vkCreateDisplayPlaneSurfaceKHR, surface);
    return g_get(instance, name);
}
