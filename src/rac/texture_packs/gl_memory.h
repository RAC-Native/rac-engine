#pragma once
// Include after the host's GL loader and GLFW.
#include "memory.h"

namespace rac::packs {
inline void use_gl_memory() {
    set_query(nullptr, [](void*) -> Memory {
        if (!glfwGetCurrentContext()) return {};
        // NVX is also exposed by Mesa on some integrated GPUs. Its total may
        // include host memory. Prefer the dedicated value and ask GLX about UMA.
        unsigned shared = 1, megabytes = 0;
#ifdef __linux__
        if (glfwExtensionSupported("GLX_MESA_query_renderer")) {
            using QueryRenderer = int (*)(int, unsigned*);
            auto query = reinterpret_cast<QueryRenderer>(glfwGetProcAddress("glXQueryCurrentRendererIntegerMESA"));
            if (query) {
                query(0x8187, &megabytes);
                query(0x8188, &shared);
            }
        }
#endif
        if (glfwExtensionSupported("GL_NVX_gpu_memory_info")) {
            GLint total = 0, free = 0;
            glGetIntegerv(0x9047, &total);
            glGetIntegerv(0x9049, &free);
            if (total > 0 && free >= 0) return {std::uint64_t(total) << 10, std::uint64_t(free) << 10, shared != 0};
        }
        if (megabytes && glfwExtensionSupported("GL_ATI_meminfo")) {
            GLint values[4]{};
            glGetIntegerv(0x87fc, values);
            if (values[0] >= 0) return {std::uint64_t(megabytes) << 20, std::uint64_t(values[0]) << 10, shared != 0};
        }
        return {};
    });
}
} // namespace rac::packs
