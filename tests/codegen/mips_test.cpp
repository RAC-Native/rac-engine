// tests/codegen/mips_test.cpp: mips2cpp.py's C++ against the R5900 interpreter, on the programs mips_programs.py makes up. Both start from
// the same memory and must leave the same: the 128-bit registers, HI / LO, the FPU's and VU0's, and what was stored.
#include "mips_test.h"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
// (no hardware here: no program reaches it)
std::uint32_t hw_read32(std::uint32_t) { std::abort(); }
void hw_write32(std::uint32_t, std::uint32_t) { std::abort(); }
std::uint64_t hw_read64(std::uint32_t) { std::abort(); }
void hw_write64(std::uint32_t, std::uint64_t) { std::abort(); }
bool hw_write128(std::uint32_t, std::uint64_t, std::uint64_t) { std::abort(); }
std::string disc_boot_elf_path() { return {}; }

namespace {
constexpr std::size_t kSize = 0x1000;

// registers and memory a game has, and the edges: small numbers, sign bits, all ones
void fill(std::mt19937_64& rnd, std::vector<std::uint8_t>& in, std::vector<std::uint8_t>& work) {
    const auto put = [&](std::size_t at, const auto& v) { std::memcpy(in.data() + at, &v, sizeof v); };
    const std::uint64_t edge[] = {0, 1, ~0ull, 0x7fffffffu, 0xffffffff80000000u, 0x80000000u, 0x7fffffffffffffffu, 0x8000000000000000u, 0x7fff8000u, 0x00ff00ff00ff00ffu};
    for (auto& b : work) b = static_cast<std::uint8_t>(rnd());
    for (std::size_t at = 0; at + 8 <= in.size(); at += 8) {
        const std::uint64_t any = rnd();
        put(at, any % 4 == 0 ? edge[(any >> 8) % 10] : any % 4 == 1 ? static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(any >> 32))) : rnd());
    }
    std::uniform_real_distribution<float> number(-1000.0f, 1000.0f);
    for (std::size_t i = 0; i < 16; ++i) put(0x200 + 4 * i, rnd() % 6 == 0 ? static_cast<float>(static_cast<int>(rnd() % 5) - 2) : number(rnd));
    for (std::size_t i = 0; i < 32 * 4; ++i) put(0x300 + 4 * i, rnd() % 6 == 0 ? static_cast<float>(static_cast<int>(rnd() % 5) - 2) : number(rnd));
}

int run() {
    std::mt19937_64 rnd(7);
    int bad = 0;
    std::vector<std::uint8_t> in(kSize), work(kSize);
    const auto start = [&] {
        std::memcpy(ee_ram_ptr_write(kIn, kSize), in.data(), kSize);
        std::memcpy(ee_ram_ptr_write(kWork, kSize), work.data(), kSize);
        std::memset(ee_ram_ptr_write(kOut, kSize), 0, kSize);
    };
    const auto left = [&] {
        std::vector<std::uint8_t> v(2 * kSize);
        std::memcpy(v.data(), ee_ram_ptr_read(kWork), kSize);
        std::memcpy(v.data() + kSize, ee_ram_ptr_read(kOut), kSize - 8);  // (the last: $ra as the program was entered)
        return v;
    };
    EeInterpreter interp;
    interp.set_hook(kCallee, [](EeCpu& c) {
        eer::Q128 r[32];
        for (int i : {4, 5}) r[i].lo = c.gpr[i].lo;
        callee(r[4], r[5], r[2], r[3], r[8]);
        for (int i : {2, 3, 8}) c.gpr[i].lo = r[i].lo;
    });
    for (std::size_t n = 0; n < kProgramCount; ++n) {
        const Program& p = kPrograms[n];
        const std::uint32_t code = kCode + static_cast<std::uint32_t>(n) * 0x2000u;
        std::memcpy(ee_ram_ptr_write(code, p.count * 4), p.words, p.count * 4);
        for (int round = 0; round < 25; ++round) {
            fill(rnd, in, work);
            start();
            interp.cpu() = EeCpu{};
            interp.cpu().vu0 = &interp.vu0();
            interp.vu0() = VUState{};
            interp.vu0().vf[0].f[3] = 1.0f;
            if (!interp.call(code, {}, kWork + 0x800, 100000)) {
                std::printf("program %zu: the interpreter: %s\n", n, interp.error().c_str());
                ++bad;
                break;
            }
            const auto want = left();
            start();
            vu0::global().st = VUState{};
            vu0::global().st.vf[0].f[3] = 1.0f;
            p.run(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
            const auto got = left();
            if (got == want) continue;
            ++bad;
            std::printf("program %zu, round %d: differs at", n, round);
            int said = 0;
            for (std::size_t at = 0; at < want.size() && said < 6; at += 4)
                if (std::memcmp(&got[at], &want[at], 4) != 0) {
                    std::uint32_t g, w;
                    std::memcpy(&g, &got[at], 4), std::memcpy(&w, &want[at], 4);
                    std::printf(" %s+%03zx: %08x, the interpreter's %08x;", at < kSize ? "work" : "out", at % kSize, g, w), ++said;
                }
            std::printf("\n");
            break;
        }
    }
    std::printf("mips2cpp: %zu programs, %d differ\n", kProgramCount, bad);
    return bad != 0;
}
}  // namespace
}  // namespace RAC_PS2_NS

int main() {
    using namespace RAC_PS2_NS;
    init_memory();
    ps2fpu::enter_ee_rounding();
    return run();
}
