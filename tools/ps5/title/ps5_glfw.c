// tools/ps5/title/ps5_glfw.c: the part of GLFW 3.4's interface (its header, <GLFW/glfw3.h>, zlib licence) that the games and Dear
// ImGui call, for a PS5 app: one window as large as the display, Vulkan by the driver linked into the program (RADV:
// VK_KHR_display over VideoOut), the player's DualSense as joystick 0, no keyboard and no mouse. The touchpad and OPTIONS held for
// a second ask the window to close, as its close button does elsewhere.
#define VK_USE_PLATFORM_DISPLAY_KHR 1
#include <vulkan/vulkan.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ps5_sce.h"

#ifndef RAC_PS5_WIDTH  // (tools/ps5/fake: a small one, drawn by the CPU)
#define RAC_PS5_WIDTH 3840
#define RAC_PS5_HEIGHT 2160
#endif
enum { kWidth = RAC_PS5_WIDTH, kHeight = RAC_PS5_HEIGHT };  // (what VideoOut takes; the console scales it to the display's own)

extern VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char* name);

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static double g_start = 0;
static int g_window, g_monitor, g_cursor;  // (their addresses are the handles)
static int g_close = 0;
static void* g_user = NULL;
static double g_mouse_x = 0, g_mouse_y = 0;
static int g_modes[8];

// ---- the pad ----
// scePadReadState's data: the offsets used here, in a buffer larger than it
enum { kButtons = 0, kSticks = 4, kTriggers = 8, kConnected = 76, kDataSize = 256 };
static int g_pad = -1;
static GLFWgamepadstate g_state;
static unsigned char g_raw_buttons[15];
static float g_axes[6] = {0, 0, 0, 0, -1, -1};
static int g_present = 0;
static GLFWjoystickfun g_joystick_changed = NULL;

static void pad_open(void) {
    sceUserServiceInitialize(NULL);
    scePadInit();
    int user = -1;
    if (sceUserServiceGetInitialUser(&user) < 0 || user < 0) sceUserServiceGetForegroundUser(&user);
    g_pad = scePadOpen(user, 0, 0, NULL);
    if (g_pad < 0) g_pad = scePadGetHandle(user, 0, 0);  // (open already)
    fprintf(stderr, "[ps5] user 0x%x, pad 0x%x\n", (unsigned)user, (unsigned)g_pad);
    if (g_pad >= 0) scePadSetVibrationMode(g_pad, 2);  // (the two motors of older pads)
}
static void pad_read(void) {
    // by GLFW's buttons (A, B, X, Y, the bumpers, back, start, guide, the sticks, up, right, down, left)
    static const unsigned kMasks[15] = {0x4000, 0x2000, 0x8000, 0x1000, 0x0400, 0x0800, 0x100001, 0x0008, 0, 0x0002, 0x0004, 0x0010, 0x0020, 0x0040, 0x0080};
    _Alignas(16) unsigned char data[kDataSize] = {0};
    unsigned buttons = 0;
    const int read = g_pad >= 0 && scePadReadState(g_pad, data) >= 0 && data[kConnected] != 0;
    memcpy(&buttons, data + kButtons, sizeof buttons);
    const int ours = read && (buttons & 0x80000000u) == 0;  // (else the PS menu is open)
    if (!ours) buttons = 0;

    static double since = 0;
    const unsigned leave = 0x100008;
    if ((buttons & leave) != leave) {
        since = 0;
    } else {
        if (since == 0) since = now();
        else if (now() - since >= 1.0) g_close = 1;
        buttons &= ~leave;  // (not the game's)
    }
    for (int i = 0; i < 15; ++i) g_raw_buttons[i] = g_state.buttons[i] = (buttons & kMasks[i]) != 0 ? GLFW_PRESS : GLFW_RELEASE;
    for (int i = 0; i < 4; ++i) g_axes[i] = ours ? ((float)data[kSticks + i] - 127.5f) / 127.5f : 0.0f;
    // (a stick at rest reads 128, or one beside it)
    for (int i = 0; i < 4; ++i)
        if (g_axes[i] > -0.02f && g_axes[i] < 0.02f) g_axes[i] = 0.0f;
    for (int i = 0; i < 2; ++i) g_axes[4 + i] = ours ? (float)data[kTriggers + i] / 127.5f - 1.0f : -1.0f;
    memcpy(g_state.axes, g_axes, sizeof g_state.axes);
    if (g_present != read) {
        g_present = read;
        if (g_joystick_changed != NULL) g_joystick_changed(GLFW_JOYSTICK_1, read ? GLFW_CONNECTED : GLFW_DISCONNECTED);
    }
}
// The two motors, 0 to 255 (rac/pad/rumble.cpp)
int rac_ps5_rumble(int low, int high) {
    const unsigned char motors[2] = {(unsigned char)low, (unsigned char)high};
    return g_pad >= 0 && scePadSetVibration(g_pad, motors) >= 0;
}

int glfwInit(void) {
    if (g_start == 0) {
        g_start = now();
        pad_open();
        pad_read();
    }
    return GLFW_TRUE;
}
void glfwTerminate(void) {
    if (g_pad >= 0) {
        rac_ps5_rumble(0, 0);
        scePadClose(g_pad);
    }
    g_pad = -1;
    g_start = 0;
}
void glfwPollEvents(void) { pad_read(); }
void glfwWaitEventsTimeout(double s) {
    usleep((unsigned)(s * 1e6));
    pad_read();
}
double glfwGetTime(void) { return now() - g_start; }
int glfwGetPlatform(void) { return GLFW_PLATFORM_NULL; }
int glfwGetError(const char** text) {
    if (text != NULL) *text = NULL;
    return GLFW_NO_ERROR;
}
GLFWerrorfun glfwSetErrorCallback(GLFWerrorfun f) { return (void)f, NULL; }

int glfwJoystickPresent(int j) { return j == GLFW_JOYSTICK_1 && g_present; }
int glfwJoystickIsGamepad(int j) { return glfwJoystickPresent(j); }
const char* glfwGetJoystickName(int j) { return glfwJoystickPresent(j) ? "DualSense Wireless Controller" : NULL; }
const char* glfwGetGamepadName(int j) { return glfwGetJoystickName(j); }
const char* glfwGetJoystickGUID(int j) { return glfwJoystickPresent(j) ? "030000004c050000e60c000011810000" : NULL; }
int glfwGetGamepadState(int j, GLFWgamepadstate* s) {
    if (!glfwJoystickPresent(j)) return GLFW_FALSE;
    *s = g_state;
    return GLFW_TRUE;
}
const float* glfwGetJoystickAxes(int j, int* n) { return *n = glfwJoystickPresent(j) ? 6 : 0, g_axes; }
const unsigned char* glfwGetJoystickButtons(int j, int* n) { return *n = glfwJoystickPresent(j) ? 15 : 0, g_raw_buttons; }
const unsigned char* glfwGetJoystickHats(int j, int* n) {
    static const unsigned char none[1] = {0};
    return (void)j, *n = 0, none;
}
int glfwUpdateGamepadMappings(const char* s) { return (void)s, GLFW_TRUE; }
GLFWjoystickfun glfwSetJoystickCallback(GLFWjoystickfun f) {
    const GLFWjoystickfun before = g_joystick_changed;
    g_joystick_changed = f;
    return before;
}

// ---- the display and the window ----
static GLFWmonitor* g_monitors[1];
static const GLFWvidmode kMode = {kWidth, kHeight, 8, 8, 8, 60};
GLFWmonitor* glfwGetPrimaryMonitor(void) { return (GLFWmonitor*)&g_monitor; }
GLFWmonitor** glfwGetMonitors(int* n) {
    g_monitors[0] = glfwGetPrimaryMonitor();
    *n = 1;
    return g_monitors;
}
const char* glfwGetMonitorName(GLFWmonitor* m) { return (void)m, "TV"; }
const GLFWvidmode* glfwGetVideoMode(GLFWmonitor* m) { return (void)m, &kMode; }
const GLFWvidmode* glfwGetVideoModes(GLFWmonitor* m, int* n) { return (void)m, *n = 1, &kMode; }
void glfwGetMonitorPos(GLFWmonitor* m, int* x, int* y) {
    (void)m;
    if (x != NULL) *x = 0;
    if (y != NULL) *y = 0;
}
void glfwGetMonitorWorkarea(GLFWmonitor* m, int* x, int* y, int* w, int* h) {
    glfwGetMonitorPos(m, x, y);
    if (w != NULL) *w = kWidth;
    if (h != NULL) *h = kHeight;
}
void glfwGetMonitorContentScale(GLFWmonitor* m, float* x, float* y) {
    (void)m;
    if (x != NULL) *x = 1;
    if (y != NULL) *y = 1;
}
GLFWmonitorfun glfwSetMonitorCallback(GLFWmonitorfun f) { return (void)f, NULL; }

void glfwWindowHint(int hint, int value) { (void)hint, (void)value; }
void glfwDefaultWindowHints(void) {}
GLFWwindow* glfwCreateWindow(int w, int h, const char* title, GLFWmonitor* m, GLFWwindow* share) {
    (void)w, (void)h, (void)title, (void)m, (void)share;
    sceSystemServiceHideSplashScreen();
    return (GLFWwindow*)&g_window;
}
void glfwDestroyWindow(GLFWwindow* w) { (void)w; }
int glfwWindowShouldClose(GLFWwindow* w) { return (void)w, g_close; }
void glfwSetWindowShouldClose(GLFWwindow* w, int v) { (void)w, g_close = v; }
void glfwSetWindowTitle(GLFWwindow* w, const char* t) { (void)w, (void)t; }
void glfwGetWindowSize(GLFWwindow* w, int* x, int* y) {
    (void)w;
    if (x != NULL) *x = kWidth;
    if (y != NULL) *y = kHeight;
}
void glfwGetFramebufferSize(GLFWwindow* w, int* x, int* y) { glfwGetWindowSize(w, x, y); }
void glfwGetWindowPos(GLFWwindow* w, int* x, int* y) { (void)w, glfwGetMonitorPos(NULL, x, y); }
void glfwGetWindowContentScale(GLFWwindow* w, float* x, float* y) { (void)w, glfwGetMonitorContentScale(NULL, x, y); }
void glfwSetWindowPos(GLFWwindow* w, int x, int y) { (void)w, (void)x, (void)y; }
void glfwSetWindowSize(GLFWwindow* w, int x, int y) { (void)w, (void)x, (void)y; }
GLFWmonitor* glfwGetWindowMonitor(GLFWwindow* w) { return (void)w, glfwGetPrimaryMonitor(); }  // (it always fills the display)
void glfwSetWindowMonitor(GLFWwindow* w, GLFWmonitor* m, int x, int y, int ww, int hh, int rate) { (void)w, (void)m, (void)x, (void)y, (void)ww, (void)hh, (void)rate; }
int glfwGetWindowAttrib(GLFWwindow* w, int a) {
    (void)w;
    return a == GLFW_FOCUSED || a == GLFW_VISIBLE ? GLFW_TRUE : a == GLFW_CLIENT_API ? GLFW_NO_API : GLFW_FALSE;
}
void glfwSetWindowAttrib(GLFWwindow* w, int a, int v) { (void)w, (void)a, (void)v; }
void glfwSetWindowOpacity(GLFWwindow* w, float o) { (void)w, (void)o; }
void glfwShowWindow(GLFWwindow* w) { (void)w; }
void glfwFocusWindow(GLFWwindow* w) { (void)w; }
void glfwSetWindowUserPointer(GLFWwindow* w, void* p) { (void)w, g_user = p; }
void* glfwGetWindowUserPointer(GLFWwindow* w) { return (void)w, g_user; }
GLFWwindow* glfwGetCurrentContext(void) { return NULL; }
void glfwMakeContextCurrent(GLFWwindow* w) { (void)w; }
void glfwSwapBuffers(GLFWwindow* w) { (void)w; }
void glfwSwapInterval(int i) { (void)i; }
int glfwExtensionSupported(const char* e) { return (void)e, GLFW_FALSE; }
GLFWglproc glfwGetProcAddress(const char* n) { return (void)n, NULL; }  // (no OpenGL)

// ---- no keyboard, no mouse ----
int glfwGetKey(GLFWwindow* w, int k) { return (void)w, (void)k, GLFW_RELEASE; }
const char* glfwGetKeyName(int k, int s) { return (void)k, (void)s, NULL; }
int glfwGetKeyScancode(int k) { return (void)k, -1; }
int glfwGetMouseButton(GLFWwindow* w, int b) { return (void)w, (void)b, GLFW_RELEASE; }
void glfwGetCursorPos(GLFWwindow* w, double* x, double* y) {
    (void)w;
    if (x != NULL) *x = g_mouse_x;
    if (y != NULL) *y = g_mouse_y;
}
void glfwSetCursorPos(GLFWwindow* w, double x, double y) { (void)w, g_mouse_x = x, g_mouse_y = y; }
int glfwGetInputMode(GLFWwindow* w, int m) { return (void)w, m >= GLFW_CURSOR && m < GLFW_CURSOR + 8 && g_modes[m - GLFW_CURSOR] != 0 ? g_modes[m - GLFW_CURSOR] : m == GLFW_CURSOR ? GLFW_CURSOR_NORMAL : 0; }
void glfwSetInputMode(GLFWwindow* w, int m, int v) {
    (void)w;
    if (m >= GLFW_CURSOR && m < GLFW_CURSOR + 8) g_modes[m - GLFW_CURSOR] = v;
}
int glfwRawMouseMotionSupported(void) { return GLFW_FALSE; }
GLFWcursor* glfwCreateCursor(const GLFWimage* i, int x, int y) { return (void)i, (void)x, (void)y, (GLFWcursor*)&g_cursor; }
GLFWcursor* glfwCreateStandardCursor(int s) { return (void)s, (GLFWcursor*)&g_cursor; }
void glfwDestroyCursor(GLFWcursor* c) { (void)c; }
void glfwSetCursor(GLFWwindow* w, GLFWcursor* c) { (void)w, (void)c; }
void glfwSetClipboardString(GLFWwindow* w, const char* s) { (void)w, (void)s; }
const char* glfwGetClipboardString(GLFWwindow* w) { return (void)w, ""; }
#define NO_CALLBACK(name, type) \
    type name(GLFWwindow* w, type f) { return (void)w, (void)f, (type)NULL; }
NO_CALLBACK(glfwSetKeyCallback, GLFWkeyfun)
NO_CALLBACK(glfwSetCharCallback, GLFWcharfun)
NO_CALLBACK(glfwSetMouseButtonCallback, GLFWmousebuttonfun)
NO_CALLBACK(glfwSetCursorPosCallback, GLFWcursorposfun)
NO_CALLBACK(glfwSetCursorEnterCallback, GLFWcursorenterfun)
NO_CALLBACK(glfwSetScrollCallback, GLFWscrollfun)
NO_CALLBACK(glfwSetWindowFocusCallback, GLFWwindowfocusfun)
NO_CALLBACK(glfwSetWindowCloseCallback, GLFWwindowclosefun)
NO_CALLBACK(glfwSetWindowPosCallback, GLFWwindowposfun)
NO_CALLBACK(glfwSetWindowSizeCallback, GLFWwindowsizefun)
NO_CALLBACK(glfwSetFramebufferSizeCallback, GLFWframebuffersizefun)

// ---- Vulkan ----
int glfwVulkanSupported(void) { return GLFW_TRUE; }
const char** glfwGetRequiredInstanceExtensions(uint32_t* n) {
    static const char* names[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME};
    *n = 2;
    return names;
}
GLFWvkproc glfwGetInstanceProcAddress(VkInstance i, const char* n) { return (GLFWvkproc)vk_icdGetInstanceProcAddr(i, n); }
#define GET(name) const PFN_##name name = (PFN_##name)vk_icdGetInstanceProcAddr(instance, #name)
VkResult glfwCreateWindowSurface(VkInstance instance, GLFWwindow* w, const VkAllocationCallbacks* allocator, VkSurfaceKHR* surface) {
    (void)w;
    GET(vkEnumeratePhysicalDevices);
    GET(vkGetPhysicalDeviceDisplayPropertiesKHR);
    GET(vkGetDisplayModePropertiesKHR);
    GET(vkCreateDisplayPlaneSurfaceKHR);
    if (!vkEnumeratePhysicalDevices || !vkGetPhysicalDeviceDisplayPropertiesKHR || !vkGetDisplayModePropertiesKHR || !vkCreateDisplayPlaneSurfaceKHR)
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    uint32_t n = 1;
    if (vkEnumeratePhysicalDevices(instance, &n, &gpu) < 0 || n == 0) return VK_ERROR_INITIALIZATION_FAILED;
    VkDisplayPropertiesKHR display;
    n = 1;
    if (vkGetPhysicalDeviceDisplayPropertiesKHR(gpu, &n, &display) < 0 || n == 0) return VK_ERROR_INITIALIZATION_FAILED;
    VkDisplayModePropertiesKHR modes[16];
    n = 16;
    if (vkGetDisplayModePropertiesKHR(gpu, display.display, &n, modes) < 0 || n == 0) return VK_ERROR_INITIALIZATION_FAILED;
    // (the games' pace is 59.94 Hz: the mode nearest to it, where a console offers 119.88 Hz too)
    uint32_t best = 0;
    for (uint32_t i = 0; i < n; ++i) {
        fprintf(stderr, "[ps5] display mode %ux%u at %u mHz\n", modes[i].parameters.visibleRegion.width, modes[i].parameters.visibleRegion.height, modes[i].parameters.refreshRate);
        if (abs((int)modes[i].parameters.refreshRate - 59940) < abs((int)modes[best].parameters.refreshRate - 59940)) best = i;
    }
    const VkDisplaySurfaceCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR,
        .displayMode = modes[best].displayMode,
        .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .globalAlpha = 1.0f,
        .alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
        .imageExtent = modes[best].parameters.visibleRegion,
    };
    return vkCreateDisplayPlaneSurfaceKHR(instance, &info, allocator, surface);
}
