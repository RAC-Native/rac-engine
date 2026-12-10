// G2: what rac2's replica (runtime/gs/gs_emu.cpp, gs_raster.cpp at 9883cd7) links against beyond itself. None of it is on the
// path the test drives (GIF data, register writes, transfers, textures): each stub stops the test if it is reached.
#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/fx_native.h>
#include <runtime/mrp/sky_native.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/vu/vu1.h>

#include <cstdio>
#include <cstdlib>

[[noreturn]] static void reached(const char* what) {
    std::fprintf(stderr, "g2: rac2's replica reached %s (a stub)\n", what);
    std::abort();
}
namespace rac2 {
namespace ee_detail {
u8* g_ram = nullptr;
u8* g_spr = nullptr;
u32 g_read_last = 0;
}  // namespace ee_detail
void* ee_ram_ptr_slow(u32, bool, u32) { reached("ee_ram_ptr_slow"); }
namespace mrp {
const char* fx_kind_name(uint8_t) { return "none"; }
bool fx_native_on() { return false; }
int moby_draw_mode() { return 0; }
bool moby_group_q(const TieDraw&, uint32_t, float&, float&) { reached("moby_group_q"); }
bool tfrag_w_bounds(const TfragRecord&, double&, double&) { reached("tfrag_w_bounds"); }
void tie_expand(const TieDraw&, uint8_t*) { reached("tie_expand"); }
bool tie_w_bounds(const TieDraw&, const TieGroup&, double&, double&) { reached("tie_w_bounds"); }
void tie_triangles(const TieDraw&, uint32_t, uint64_t, bool, std::vector<gs::Vertex>&) { reached("tie_triangles"); }
bool tfrag_expand(const TfragRecord&, std::vector<TfragPacket>&) { reached("tfrag_expand"); }
void sky_primitives(const SkyFrame&, const gs::DrawState*, const gs::DrawState*, uint64_t,
                    const std::vector<std::pair<uint64_t, std::shared_ptr<const gs::TexImage>>>&, const std::function<void(gs::Primitive&)>&) {
    reached("sky_primitives");
}
}  // namespace mrp
namespace vu1 {
thread_local uint32_t g_last_start = 0;
thread_local uint32_t g_last_prog = 0;
uint32_t vif_data_bytes(const Vu1&, uint32_t) { reached("vif_data_bytes"); }
bool vif1_command(Vu1&, uint32_t, const uint8_t*, const KickSink&) { reached("vif1_command"); }
Vu1& vu1_global() { reached("vu1_global"); }
}  // namespace vu1
}  // namespace rac2
