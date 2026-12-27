// G2: what rac2's replica (runtime/gs/gs_emu.cpp, gs_raster.cpp at 9883cd7) links against beyond itself. The EE memory is the test's
// buffer (g2_replica.cpp sets ee_detail::g_ram); the VU1 is the test's fake (fake_vu1.h, g2_rac2_vu); the MRP's are not on the tested
// path: each of those stops the test if it is reached.
#include <runtime/kernel/ee_memory.h>
#include <runtime/mrp/fx_native.h>
#include <runtime/mrp/sky_native.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/vu/vu1.h>

#include "fake_vu1.h"

#include <cstdio>
#include <cstdlib>
#include <vector>
#include <memory>
#include <functional>

FakeVu1& g2_rac2_vu() {
    static FakeVu1 v;
    return v;
}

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
void* ee_ram_ptr_slow(u32, bool, u32) { return nullptr; }  // (address 0, or past the test's memory: the chain ends)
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
uint32_t vif_data_bytes(const Vu1&, uint32_t code) { return g2_rac2_vu().data_bytes(code); }
bool vif1_command(Vu1&, uint32_t code, const uint8_t* data, const KickSink& kick) {
    g2_rac2_vu().command(code, data, [&](const uint8_t* d, uint32_t q, uint32_t start) {
        g_last_start = start;
        g_last_prog = 0;
        kick(d, q);
    });
    return true;
}
Vu1& vu1_global() {
    static Vu1* vu = new Vu1();
    return *vu;
}
}  // namespace vu1
}  // namespace rac2
