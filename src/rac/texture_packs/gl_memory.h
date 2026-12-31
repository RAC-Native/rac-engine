#pragma once
// Include after the host's GL loader and GLFW.
#include "memory.h"
#ifdef __linux__
#include <cstdio>
#include <cstring>
#include <unistd.h>
#endif

namespace rac::packs {
#ifdef __linux__
// Wayland has no GLX renderer query. Check the current EGL render node,
// never the first adapter in the system. AMDGPU exposes this only on APUs.
inline bool egl_uma() {
    if (!glfwExtensionSupported("EGL_MESA_query_driver")) return false;
    auto current = reinterpret_cast<void* (*)()>(glfwGetProcAddress("eglGetCurrentDisplay"));
    auto query = reinterpret_cast<unsigned (*)(void*, int, std::intptr_t*)>(glfwGetProcAddress("eglQueryDisplayAttribEXT"));
    auto device_string = reinterpret_cast<const char* (*)(void*, int)>(glfwGetProcAddress("eglQueryDeviceStringEXT"));
    auto display = current ? current() : nullptr;
    std::intptr_t device = 0;
    if (!display || !query || !device_string || !query(display, 0x322C, &device) || !device) return false; // EGL_DEVICE_EXT
    auto handle = reinterpret_cast<void*>(device);
    auto extensions = device_string(handle, 0x3055);
    if (!extensions || !std::strstr(extensions, "EGL_EXT_device_drm_render_node")) return false;
    auto node = device_string(handle, 0x3377); // EGL_DRM_RENDER_NODE_FILE_EXT
    unsigned index;
    char extra;
    if (!node || std::sscanf(node, "/dev/dri/renderD%u%c", &index, &extra) != 1) return false;
    char path[80];
    std::snprintf(path, sizeof(path), "/sys/class/drm/renderD%u/device/uma/carveout", index);
    return access(path, F_OK) == 0;
}
#endif

inline void use_gl_memory() {
    set_query(nullptr, [](void*) -> Memory {
        if (!glfwGetCurrentContext()) return {};
        // Unknown keeps the shared RAM cap but cannot spend auxiliary memory.
        enum { unknown, local, shared } kind = unknown;
        unsigned megabytes = 0;
#ifdef __linux__
        if (glfwExtensionSupported("GLX_MESA_query_renderer")) {
            using QueryRenderer = int (*)(int, unsigned*);
            auto query = reinterpret_cast<QueryRenderer>(glfwGetProcAddress("glXQueryCurrentRendererIntegerMESA"));
            if (query) {
                unsigned uma = 0;
                if (!query(0x8187, &megabytes)) megabytes = 0;
                if (query(0x8188, &uma)) kind = uma ? shared : local;
            }
        } else if (egl_uma()) {
            kind = shared;
        }
#endif
        if (glfwExtensionSupported("GL_NVX_gpu_memory_info")) {
            GLint total = 0, free = 0;
            glGetIntegerv(0x9047, &total);
            glGetIntegerv(0x9049, &free);
            if (total > 0 && free >= 0) {
                if (kind == shared && glfwExtensionSupported("GL_ATI_meminfo")) {
                    GLint combined = 0, values[4]{};
                    glGetIntegerv(0x9048, &combined); // NVX total including staging memory
                    glGetIntegerv(0x87fc, values);   // ATI free texture memory, auxiliary pool at [2]
                    // Match RADV's APU split: two thirds of VRAM + GTT are device-local.
                    if (combined > total && free <= total && values[2] >= 0 && values[2] <= combined - total) {
                        auto local_bytes = [](std::uint64_t kib) { return kib * 1024 * 2 / 3; };
                        return {local_bytes(combined), local_bytes(free + values[2]), true};
                    }
                }
                return {std::uint64_t(total) << 10, std::uint64_t(free) << 10, kind != local};
            }
        }
        if (megabytes && glfwExtensionSupported("GL_ATI_meminfo")) {
            GLint values[4]{};
            glGetIntegerv(0x87fc, values);
            if (values[0] >= 0) return {std::uint64_t(megabytes) << 20, std::uint64_t(values[0]) << 10, kind != local};
        }
        return {};
    });
}
} // namespace rac::packs
