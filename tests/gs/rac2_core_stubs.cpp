// G2b: what rac2's GPU core (src/render/gs/gs_core.cpp) and its headless Vulkan device (src/render/vk/vk_gs_device.cpp,
// vk_headless.cpp, vk_tfrag.cpp at 9883cd7) link against beyond the replica (rac2_stubs.cpp). The MRP is off (its switches say so),
// the profiler and the stall watch are idle, the window's renderer is never asked for; a stub that would matter stops the test.
#include <runtime/mrp/chain_2d.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/mrp/world_assets.h>
#include <runtime/mrp/world_chain.h>
#include <runtime/vu/vu1.h>

#if __has_include(<rac_game/prof.h>)  // (rac2 on the engine's profiler and platform: native/1.0, 0088c98)
#define G2B_RAC2_ENGINE 1
#include <rac/platform/platform.h>
#include <rac/profiler/host_profiler.h>
#include <rac/profiler/stall_dump.h>
#else  // (polish 9883cd7: rac2's own)
#define G2B_RAC2_ENGINE 0
#include "profiler/host_profiler.h"
#include "profiler/stall_dump.h"
#include "platform/platform.h"
#endif
#include "render/vk/vk_context.h"

#include <cstdio>
#include <cstdlib>

[[noreturn]] static void reached(const char* what) {
    std::fprintf(stderr, "g2b: rac2's core reached %s (a stub)\n", what);
    std::abort();
}
namespace rac2 {
namespace mrp {
int chain_2d_mode() { return 0; }
bool g_tfrag_gpu = false;
bool texture_assets_start() { return false; }
bool texture_assets_ready() { return false; }
const formats::Texture* texture_asset(std::uint64_t, int&, std::uint64_t&) { return nullptr; }
int tfrag_mode() { return 0; }
bool tfrag_triangles(const TfragDraw&, uint32_t, uint64_t, bool, std::vector<gs::Vertex>&, std::vector<uint8_t>*) { reached("tfrag_triangles"); }
void moby_native_cpu(const TieDraw&, std::vector<uint32_t>&, std::vector<uint32_t>&) { reached("moby_native_cpu"); }
const std::vector<uint32_t>& tie_col(const TieDraw&) { reached("tie_col"); }
bool world_assets_start() { return false; }
const formats::Texture* world_group_texture(const TieTemplate&, uint32_t, uint64_t&) { reached("world_group_texture"); }
bool world_native_on() { return false; }
}  // namespace mrp
#if !G2B_RAC2_ENGINE
namespace platform {
std::filesystem::path data_dir() { return std::filesystem::temp_directory_path(); }
}  // namespace platform
namespace prof {
namespace detail {
std::atomic<bool> g_on{false};
void zone_begin(Stage) {}
void zone_end() {}
}  // namespace detail
std::uint64_t vsyncs_total() { return 0; }
void gpu_unavailable(const char*) {}
void gpu_time(GpuLane, double, double, double) {}
}  // namespace prof
namespace stall {
void submit(const char*, std::uint64_t, std::uint64_t, std::uint64_t) {}
Wait::Wait(const char*, std::uint64_t, std::uint64_t, FenceQuery, const void*) {}
Wait::~Wait() {}
}  // namespace stall
#endif
namespace render {
bool vulkan_context(Renderer&, VkContext&) { reached("vulkan_context"); }
}  // namespace render
namespace vu1 {
uint64_t program_hash(uint32_t) { return 0; }
}  // namespace vu1
}  // namespace rac2
#if G2B_RAC2_ENGINE
namespace rac::platform {
std::filesystem::path data_dir() { return std::filesystem::temp_directory_path(); }
}  // namespace rac::platform
namespace rac::prof {
namespace detail {
std::atomic<bool> g_on{false};
uint32_t g_zone_gen = 0;
int zone_begin(Stage) { return -1; }
void zone_end(int) {}
}  // namespace detail
std::uint64_t vsyncs_total() { return 0; }
void gpu_unavailable(const char*) {}
void gpu_time(GpuLane, double, double, double) {}
}  // namespace rac::prof
namespace rac::stall {
void submit(const char*, std::uint64_t, std::uint64_t, std::uint64_t) {}
Wait::Wait(const char*, std::uint64_t, std::uint64_t, FenceQuery, const void*) {}
Wait::~Wait() {}
}  // namespace rac::stall
#endif
