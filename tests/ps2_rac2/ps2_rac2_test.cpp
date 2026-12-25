// The VU's pipeline with the FMAC stalls, the ports' building blocks by the same count, the EE interpreter's run and undo, the SIF's
// answers for a server the host has none of: random programs, everything they leave in a hash. The expected ones were recorded when
// rac2's own sources gave the same (CMakeLists.txt, RAC2_SOURCES); but for the VU's programs, recorded again with MAXbc and MINIbc right
// where fd is ft (tests/ps2/vu_minmax_test.cpp): rac2's own sources read ft again after its first lane was written.
#if defined(RAC2_SOURCES)
#include <runtime/ee/ee_interpreter.h>
#include <runtime/ee/ps2_fpu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/sif/sif_rpc.h>
#include <runtime/vu/vu_interpreter.h>
#include <runtime/vu/vu_native_fast.h>
#else
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/ps2_fpu.h>
#include <rac/ps2/sif_rpc.h>
#include <rac/ps2/vu_interpreter.h>
#include <rac/ps2/vu_native_fast.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace rac2 {
std::string disc_boot_elf_path() { return {}; }
bool bridge_guard_init() { return false; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace rac2

using namespace rac2;

namespace {

struct Rng {
    uint64_t s;
    uint32_t u32() {
        s ^= s << 13; s ^= s >> 7; s ^= s << 17;
        return static_cast<uint32_t>((s * 0x2545f4914f6cdd1dull) >> 32);
    }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>((static_cast<uint64_t>(u32()) * n) >> 32); }
    uint32_t real() {  // a float's bits: mostly near 1, now and then zero, huge, tiny or the exponent 255
        const uint32_t k = below(16), v = u32();
        if (k == 0) return v & 0x80000000u;
        if (k == 1) return (v & 0x807fffffu) | 0x7f800000u;
        if (k == 2) return v & 0x807fffffu;
        if (k == 3) return (v & 0x807fffffu) | (v & 1 ? 0x7e800000u : 0x01000000u);
        return (v & 0x807fffffu) | ((120u + below(16)) << 23);
    }
};

uint64_t g_hash;
void mix(const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) g_hash = (g_hash ^ b[i]) * 0x100000001b3ull;
}
template <class T> void mix_v(T v) { mix(&v, sizeof v); }

// what a program can see or leave (the memory at the end only)
void mix_state(const VUState& s, const VuPipe& p) {
    mix(s.vf.data(), sizeof(VUVector) * 32);
    mix(s.vi.data(), 32);
    mix(&s.acc, 16);
    mix_v(s.q); mix_v(s.i); mix_v(s.r); mix_v(s.p);
    mix_v(s.macflag); mix_v(s.statusflag); mix_v(s.clipflag);
    mix_v(s.mac_visible); mix_v(s.status_visible); mix_v(s.clip_visible);
    mix_v(p.pc); mix_v(p.issued); mix_v(p.cycle); mix(p.ring_cycle, sizeof p.ring_cycle); mix(p.vf_ready, sizeof p.vf_ready);
    mix_v<uint32_t>(p.halted); mix_v<uint32_t>(p.q_pending); mix_v(p.q_ready); mix_v<int32_t>(p.vi_hz_reg);
}

void random_state(Rng& r, VUState& s) {
    for (auto& v : s.vf)
        for (int l = 0; l < 4; ++l) v.u[l] = r.real();
    for (int l = 0; l < 4; ++l) s.acc.u[l] = r.real();
    for (auto& i : s.vi) i = static_cast<int16_t>(r.below(64));
    uint32_t u = r.real(); std::memcpy(&s.q, &u, 4);
    u = r.real(); std::memcpy(&s.i, &u, 4);
    u = 0x3f800000u | (r.u32() >> 9); std::memcpy(&s.r, &u, 4);
    s.p = 0.0f;
    s.macflag = r.u32() & 0xffff; s.statusflag = r.u32() & 0xfff; s.clipflag = r.u32() & 0xffffff;
    s.mac_visible = s.macflag; s.status_visible = s.statusflag; s.clip_visible = s.clipflag;
    s.xtop = r.below(1024);
    for (size_t a = 0; a < s.mem.size(); a += 4) { const uint32_t w = r.real(); std::memcpy(&s.mem[a], &w, 4); }
}

// few registers, so that an instruction often waits for the last ones
uint32_t reg(Rng& r) { return r.below(8) == 0 ? 0 : 1 + r.below(6); }

uint32_t upper_op(Rng& r) {
    const uint32_t base = (r.below(16) << 21) | (reg(r) << 16) | (reg(r) << 11);
    if (r.below(8) == 0) return 0x2ff;  // NOP
    if (r.below(3) == 0) {  // to ACC, ITOF / FTOI, ABS, CLIP, OPMULA
        static const uint8_t ops[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
                                      0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2c, 0x2d, 0x2e};
        const uint32_t op = ops[r.below(sizeof ops)];
        return base | ((op >> 2) << 6) | 0x3c | (op & 3);
    }
    static const uint8_t fns[] = {0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f};
    const uint32_t fn = r.below(2) ? r.below(0x1c) : fns[r.below(sizeof fns)];
    return base | (reg(r) << 6) | fn;
}

uint32_t special2(uint32_t op) { return 0x80000000u | ((op >> 2) << 6) | 0x3c | (op & 3); }

uint32_t lower_op(Rng& r, uint32_t pc, uint32_t size, bool branch) {
    const uint32_t dest = r.below(16) << 21, ft = reg(r) << 16, fs = reg(r) << 11, it = r.below(16) << 16, is = r.below(16) << 11;
    if (branch) {
        static const uint8_t ops[] = {0x20, 0x28, 0x29, 0x2c, 0x2d, 0x2e, 0x2f};
        const uint32_t to = pc + 2 + r.below(size - pc - 2);  // (forward, inside the program)
        return (static_cast<uint32_t>(ops[r.below(sizeof ops)]) << 25) | it | is | ((to - pc - 1) & 0x7ff);
    }
    switch (r.below(14)) {
    case 0: return special2(0x38) | (r.below(16) << 21) | ft | fs;  // DIV
    case 1: return special2(r.below(2) ? 0x39 : 0x3a) | (r.below(16) << 21) | ft | fs;  // SQRT, RSQRT
    case 2: return special2(0x3b);  // WAITQ
    case 3: return special2(0x30) | dest | ft | fs;  // MOVE
    case 4: return special2(0x31) | dest | ft | fs;  // MR32
    case 5: return special2(0x34 + r.below(4)) | dest | (r.below(2) ? ft | is : it | fs);  // LQI SQI LQD SQD
    case 6: return special2(0x3c) | (r.below(4) << 21) | it | fs;  // MTIR
    case 7: return special2(0x3d) | dest | ft | is;  // MFIR
    case 8: return (r.below(2) ? 0x00000000u : 0x02000000u) | dest | ft | fs | r.below(0x400);  // LQ, SQ
    case 9: {  // the flags read
        static const uint8_t ops[] = {0x10, 0x12, 0x13, 0x14, 0x16, 0x17, 0x18, 0x1a, 0x1b, 0x1c};
        return (static_cast<uint32_t>(ops[r.below(sizeof ops)]) << 25) | it | is | r.below(0x1000);
    }
    case 10: return 0x80000000u | it | is | (r.below(16) << 6) | (0x30 + r.below(6));  // IADD ISUB IADDI IAND IOR
    case 11: return (r.below(2) ? 0x10000000u : 0x12000000u) | it | is | r.below(0x400);  // IADDIU ISUBIU
    case 12: return special2(0x6c) | is;  // XGKICK
    default: return 0x8000033c;  // NOP (MOVE.none)
    }
}

void vu_programs(Rng& r, int count) {
    auto s = std::make_unique<VUState>();
    s->xgkick_hook = [](uint32_t a) { mix_v(a); };
    std::vector<uint64_t> prog(64);
    for (int n = 0; n < count; ++n) {
        if (n % 64 == 0) random_state(r, *s);
        const uint32_t size = static_cast<uint32_t>(prog.size());
        bool was_branch = false;
        for (uint32_t pc = 0; pc < size; ++pc) {
            uint32_t up = upper_op(r), lo;
            const bool branch = !was_branch && pc + 6 < size && r.below(10) == 0;
            if (!branch && r.below(24) == 0) { up |= 0x80000000u; lo = r.real(); }  // LOI
            else lo = lower_op(r, pc, size, branch);
            was_branch = branch;
            if (pc == size - 2) { up |= 0x40000000u; }  // E
            prog[pc] = (static_cast<uint64_t>(up) << 32) | lo;
        }
        VuMicroRun run;
        run.start(*s, prog.data(), prog.size(), 0);
        while (run.step()) mix_state(*s, run.pipe());
        run.finish();
        mix_state(*s, run.pipe());
        if (n % 16 == 0) mix(s->mem.data(), s->mem.size());
    }
}

// the ports' side: the same pipeline by hand, the flags of runs of FMAC ops one at a time and together
void ports(Rng& r, int count) {
    auto s = std::make_unique<VUState>();
    random_state(r, *s);
    s->xgkick_hook = [](uint32_t a) { mix_v(a); };
    VuPipe p;
    p.size = 2048;
    p.halted = false;
    // (one draw a statement: a call's arguments come in the compiler's own order)
    auto four = [&] {
        int w[4];
        for (int& x : w) x = static_cast<int>(r.real());
        return _mm_set_epi32(w[3], w[2], w[1], w[0]);
    };
    int rg, ln;
    auto lanes = [&] { rg = static_cast<int>(reg(r)); ln = static_cast<int>(r.below(16)); };
    auto mix4 = [&](__m128i v) { alignas(16) uint32_t w[4]; _mm_store_si128(reinterpret_cast<__m128i*>(w), v); mix(w, 16); };
    for (int n = 0; n < count; ++n) {
        lanes();
        vun::rdy(p, rg, ln);
        const bool efu = r.below(6) == 0;
        vun::begin(*s, p, efu);
        const __m128i v = four();
        vun::FlagRegs one{}, many{};
        one.statusflag = many.statusflag = s->statusflag;
        mix4(vun::fin_flags<15>(*s, v));
        mix4(vun::fin_flags_keepw(*s, v));
        const __m128i a = four(), b = four(), c = four();
        vun::FinAcc acc;
        const __m128i a1 = vun::fin<15>(one, a), b1 = vun::fin<10>(one, b), c1 = vun::fin<7>(one, c);
        const __m128i a2 = vun::fin_acc0<15>(acc, a), b2 = vun::fin_acc<10>(acc, b), c2 = vun::fin_end<7>(many, acc, c);
        mix4(a1); mix4(b1); mix4(c1); mix4(a2); mix4(b2); mix4(c2);
        if (one.macflag != many.macflag || one.statusflag != many.statusflag) {
            std::printf("ports: the flags of a run together are not those of its ops one by one (%d)\n", n);
            std::exit(1);
        }
        if (efu) {
            const float q = s->q;
            const uint32_t u = r.real();
            std::memcpy(&s->q, &u, 4);
            vun::efu_issued(*s, p, q, 0x38 + static_cast<int>(r.below(3)));
        }
        if (r.below(12) == 0) vun::xgkick(*s, p, r.below(1024));
        lanes();
        vun::wrote(p, rg, ln);
        const bool taken = r.below(8) == 0;
        const uint32_t to = r.below(1024);
        vun::end(*s, p, taken, to);
        mix_state(*s, p);
    }
}

// the EE: random stores and sums, called and run from the registers; undone, the memory as before
int ee_programs(Rng& r, int count) {
    EeInterpreter ee;
    constexpr uint32_t kCode = 0x00200000, kData = 0x00300000;
    int bad = 0;
    for (uint32_t a = 0; a < 0x400; a += 4) ee_write<uint32_t>(kData + a, r.u32());
    for (int n = 0; n < count; ++n) {
        uint32_t at = kCode;
        auto put = [&](uint32_t w) { ee_write<uint32_t>(at, w); at += 4; };
        for (int k = 0; k < 24; ++k) {
            const uint32_t rs = 4 + r.below(8), rt = 8 + r.below(8), rd = 8 + r.below(8);
            static const uint8_t stores[] = {0x28, 0x29, 0x2b, 0x3f, 0x1f};  // sb sh sw sd sq
            static const uint8_t align[] = {1, 2, 4, 8, 16};
            const uint32_t w = r.below(5);
            if (r.below(2)) put((static_cast<uint32_t>(stores[w]) << 26) | (4u << 21) | (rt << 16) | (r.below(0x3f0) & ~(align[w] - 1u)));
            else put((rs << 21) | (rt << 16) | (rd << 11) | (r.below(2) ? 0x21u : 0x2du));  // addu / daddu
        }
        put(0x03e00008); put(0);  // jr ra
        for (uint32_t g = 8; g < 16; ++g) { ee.cpu().gpr[g].lo = (static_cast<uint64_t>(r.u32()) << 32) | r.u32(); ee.cpu().gpr[g].hi = r.u32(); }
        std::vector<uint8_t> before(0x400);
        std::memcpy(before.data(), ee_ram_ptr(kData), before.size());
        std::vector<EeInterpreter::Undo> undo;
        ee.set_undo_log(&undo);
        bool ok;
        if (n & 1) ok = ee.call(kCode, {kData, r.u32(), r.u32(), r.u32()}, 0x1aeff0);  // (a braced list: in order)
        else { ee.cpu().set32(4, static_cast<int32_t>(kData)); ok = ee.run(kCode); }
        ee.set_undo_log(nullptr);
        mix_v<uint32_t>(ok); mix_v<uint32_t>(static_cast<uint32_t>(undo.size()));
        for (int g = 1; g < 32; ++g) mix(&ee.cpu().gpr[g], 16);
        mix(ee_ram_ptr(kData), 0x400);
        if (n % 3 != 0) {
            EeInterpreter::undo(undo);
            bad += std::memcmp(before.data(), ee_ram_ptr(kData), before.size()) != 0;
        }
    }
    mix(ee_interp_vu0_micromem().data(), ee_interp_vu0_micromem().size() * 8);
    return bad;
}

void sif() {
    constexpr uint32_t kClient = 0x00310000, kRecv = 0x00311000;
    for (uint32_t a = 0; a < 64; a += 4) { ee_write<uint32_t>(kClient + a, 0x11111111u * (a / 4 % 15)); ee_write<uint32_t>(kRecv + a, 0xa5a5a5a5u); }
    sif_rpc_register(0x80000100, [](uint32_t fno, uint32_t, uint32_t, uint32_t recv, uint32_t) { ee_write<uint32_t>(recv, fno + 1); });
    for (uint32_t sid : {0x80000100u, 0x80000592u}) {
        mix_v(sif_bind_rpc(kClient, sid, 0));
        mix_v(sif_call_rpc(kClient, 7, 0, 0, 0, kRecv, 20, 0x00123456, 5));
        mix(ee_ram_ptr(kClient), 64);
        mix(ee_ram_ptr(kRecv), 64);
    }
}

}  // namespace

int main(int argc, char** argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 2000;
    const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 0) : 1;
    init_memory();
    ps2fpu::enter_ee_rounding();
    static const uint64_t kExpected[4] = {0x1bb3acab7f57a6f3ull, 0xccd5b2206d0f2321ull, 0x473aa1ed5d6c8067ull, 0xdaf84e533e88478bull};
    int fail = 0;
    for (int part = 0; part < 4; ++part) {
        static const char* const names[4] = {"the VU's programs", "the ports' pipeline", "the EE's run and undo", "the SIF's answers"};
        Rng r{seed * 0x9e3779b97f4a7c15ull + static_cast<uint64_t>(part)};
        g_hash = 0xcbf29ce484222325ull;
        int bad = 0;
        if (part == 0) vu_programs(r, n);
        else if (part == 1) ports(r, n * 20);
        else if (part == 2) bad = ee_programs(r, n);
        else sif();
        const bool known = argc <= 1;
        const bool ok = bad == 0 && (!known || g_hash == kExpected[part]);
        std::printf("%-22s 0x%016llx%s\n", names[part], static_cast<unsigned long long>(g_hash), ok ? "" : bad != 0 ? "  NOT UNDONE" : "  NOT THE EXPECTED");
        fail += !ok;
    }
    return fail != 0;
}
