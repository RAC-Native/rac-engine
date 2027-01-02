// tests/gs_wide/gs_wide_test.cpp: which flat layers the widened view takes into the margins (rac/gs_gpu/gs_wide.h), by the GS
// registers the games were seen drawing them with.
#include <rac/gs_gpu/gs_wide.h>

#include <cstdio>

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("[gs_wide] %s: %s\n", what, ok ? "ok" : "FAILED");
    g_bad += !ok;
}
}  // namespace

int main() {
    using rac::gs_gpu::flat_layer_over_all;
    // Deadlocked's cutscene bars (Catacrom's opening, frame 9100): TEST 0x5380b (ZTE, GEQUAL), ZBUF 0x100008c (Z24), z 0xfffff3
    check(flat_layer_over_all(0x5380b, 0x100008c, 0xfffff3), "Deadlocked's cutscene bars, GEQUAL from the nearest on Z24");
    check(flat_layer_over_all(0x30000, 0x100008c, 0), "ZTST ALWAYS, any depth (the haze)");
    check(!flat_layer_over_all(0x5380b, 0x100008c, 0x800000), "GEQUAL from the middle of the depth: not over all");
    check(!flat_layer_over_all(0x1380b, 0x100008c, 0xfffff3), "ZTST NEVER");
    check(flat_layer_over_all(0x7380b, 0x100008c, 0xffffff), "GREATER from the nearest on Z24");
    check(flat_layer_over_all(0x5380b, 0x200008c, 0xfff0), "GEQUAL from the nearest on Z16");
    check(!flat_layer_over_all(0x4380b, 0x100008c, 0xfffff3), "ZTE off with GEQUAL's bits: left as before");
    std::printf("[gs_wide] %s\n", g_bad == 0 ? "all ok" : "FAILED");
    return g_bad == 0 ? 0 : 1;
}
