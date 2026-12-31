// Exercise the registered GL probe without a window or a driver.
#include <cstdio>
#include <cstring>

namespace {
using GLint = int;
constexpr int kib_per_mib = 1024;
bool glx = true, nvx = true, ati = true;
int uma = 1;
int auxiliary = 48800 * kib_per_mib;

bool glfwGetCurrentContext() { return true; }
bool glfwExtensionSupported(const char* name) {
    if (!std::strcmp(name, "GLX_MESA_query_renderer")) return glx;
    if (!std::strcmp(name, "GL_NVX_gpu_memory_info")) return nvx;
    if (!std::strcmp(name, "GL_ATI_meminfo")) return ati;
    return false;
}
int renderer(int attr, unsigned* value) {
    *value = attr == 0x8187 ? 2048 : uma != 0;
    return attr == 0x8187 || uma >= 0;
}
auto glfwGetProcAddress(const char*) { return reinterpret_cast<void (*)()>(renderer); }
void glGetIntegerv(int attr, GLint* value) {
    switch (attr) {
    case 0x9047: *value = 2048 * kib_per_mib; break;
    case 0x9048: *value = 51200 * kib_per_mib; break;
    case 0x9049: *value = 584 * kib_per_mib; break;
    case 0x87fc:
        value[0] = 584 * kib_per_mib;
        value[2] = auxiliary;
        break;
    }
}
} // namespace

#include <rac/texture_packs/gl_memory.h>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "failed line %d\n", __LINE__); return 1; } } while (false)

int main() {
    using namespace rac::packs;
    constexpr auto mb = 1ull << 20;
    use_gl_memory();
    auto gpu = memory();
    CHECK(gpu.shared && gpu.total / mb == 34133 && gpu.free / mb == 32922);
    CHECK(allowance(gpu, 40960 * mb) == 2560 * mb);
    CHECK(allowance(gpu, 960 * mb) == 60 * mb);
    CHECK(allowance(gpu, 256 * mb) == 0);

    auto dedicated = [](Memory m) { return m.total == 2048 * mb && m.free == 584 * mb; };
    auxiliary = -1;
    CHECK(dedicated(memory()));
    auxiliary = 48800 * kib_per_mib;
    uma = 0;
    gpu = memory();
    CHECK(!gpu.shared && dedicated(gpu) && allowance(gpu, 40960 * mb) == gpu.free / 3);
    nvx = false;
    CHECK(dedicated(memory()) && !memory().shared); // GLX size + ATI free
    nvx = true;
    uma = -1; // failed query, even if it wrote a nonzero value
    CHECK(memory().shared && dedicated(memory()));
    glx = false;
    CHECK(memory().shared && dedicated(memory()));
    nvx = ati = false;
    CHECK(!memory().total);
}
