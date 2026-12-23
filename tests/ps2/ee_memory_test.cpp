// EE memory's ends (rac/ps2/ee_memory.h), built with the address sanitizer once in each game's form (run.sh): an access that
// starts inside and runs past the end stays in the host's own buffer, a copy longer than what is left is refused.
#include <rac/ps2/ee_journal.h>
#include <rac/ps2/ee_memory.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return "/nonexistent"; }
#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
bool bridge_guard_init() { return false; }
#endif
}  // namespace RAC_PS2_NS
using namespace RAC_PS2_NS;

static int g_bad = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "ee_memory_test.cpp:%d: %s\n", __LINE__, #x), ++g_bad)))
template <class F>
static bool refused(F f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

int main() {
    init_memory();
    constexpr u32 kEnd = 64u << 20, kSprEnd = SPR_BASE + static_cast<u32>(SPR_SIZE);
    const EeQuad q{{1, 2, 3, 4}};
    for (const u32 end : {kEnd, kSprEnd}) {
        ee_write<EeQuad>(end - 16, q);  // (the last one whole)
        CHECK(ee_read<EeQuad>(end - 16).w[3] == 4);
        ee_write<EeQuad>(end - 8, q);  // (half of it past the end)
        CHECK(ee_read<EeQuad>(end - 8).w[1] == 2);
        ee_write<uint64_t>(end - 4, 5);
        std::vector<u8> b(100000, 7), c(100000);
        ee_copy_in(end - 1000, b.data(), 1000);
        ee_copy_out(c.data(), end - 1000, 1000);
        CHECK(std::memcmp(b.data(), c.data(), 1000) == 0);
        ee_zero(end - 1000, 1000);
        CHECK(ee_read<u32>(end - 4) == 0);
        CHECK(refused([&] { ee_copy_in(end - 1000, b.data(), b.size()); }));
        CHECK(refused([&] { ee_copy_out(c.data(), end - 1000, c.size()); }));
        CHECK(refused([&] { ee_zero(end - 1000, 100000); }));
        CHECK(ee_read<u32>(end - 4) == 0);  // (refused whole: nothing written)
        CHECK(ee_is_valid_addr(end - 16, 16) && !ee_is_valid_addr(end - 16, 17) && !ee_is_valid_addr(end - 16, 0xfffffff0u));
    }
    std::vector<u8> b(3 * 4096, 9);
    CHECK(refused([&] { ee_copy_in(0x100000, b.data(), size_t{5} << 30); }));  // (more than 32 bits of it)
    CHECK(refused([&] { ee_copy_in(0, b.data(), b.size()); }));                // (a null address)
    ee_copy_in(0xa0100000, b.data(), b.size());                               // (through a mirror)
    CHECK(ee_read<u32>(0x100000) == 0x09090909u);
    // a journal gives back a long copy whole, though its first and last pages were saved before it
    ee_zero(0x200000, b.size());
    ee_journal_begin();
    ee_write<u32>(0x200000 + 4, 0);
    ee_write<u32>(0x200000 + 2 * 4096 + 4, 0);
    ee_copy_in(0x200000, b.data(), b.size());
    CHECK(ee_read<u32>(0x200000 + 4096) == 0x09090909u);
    ee_journal_restore();
    for (u32 p = 0; p < 3; ++p) CHECK(ee_read<u32>(0x200000 + p * 4096) == 0);
    // what a journal says was changed is EE memory: not what ran past the scratchpad's end
    ee_zero(kSprEnd - 16, 16);
    ee_write<EeQuad>(kSprEnd - 8, EeQuad{{0, 0, 0, 0}});
    ee_journal_begin();
    ee_write<EeQuad>(kSprEnd - 8, q);
    std::vector<EeByteRun> runs;
    ee_journal_commit(runs);
    CHECK(!runs.empty());
    for (const EeByteRun& r : runs) CHECK(ee_is_valid_addr(r.addr, static_cast<u32>(r.after.size())));
#if defined(RAC_PS2_EE_SESSION) && RAC_PS2_EE_SESSION
    // what was written past the end is not there when the RAM grows
    if (ee_session_ram_max() > kEnd) {
        ee_write<EeQuad>(kEnd - 8, q);
        CHECK(ee_session_memory(kEnd * 2));
        CHECK(ee_read<uint64_t>(kEnd) == 0);
        ee_write<EeQuad>(kEnd * 2 - 8, q);
        CHECK(ee_session_memory(0));
        ee_write<EeQuad>(kEnd - 8, q);
        CHECK(ee_session_memory(ee_session_ram_max()));
        CHECK(ee_read<uint64_t>(kEnd) == 0 && ee_read<uint64_t>(kEnd * 2) == 0);
        ee_write<EeQuad>(ee_session_ram_max() - 8, q);
    }
#endif
    shutdown_memory();
    std::printf(g_bad == 0 ? "ee memory: all checks passed\n" : "ee memory: FAILED\n");
    return g_bad != 0;
}
