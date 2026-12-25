// tests/codegen/mips_test.h: what mips_programs.py's C++ is written against (a game's own headers, in small)
#pragma once
#include <rac/ps2/ee_regs.h>

namespace RAC_PS2_NS {
inline constexpr std::uint32_t kIn = 0x00300000u, kWork = 0x00310000u, kOut = 0x00320000u, kCode = 0x00600000u, kCallee = 0x00500000u;
struct Program {
    eer::TrRet (*run)(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, float,
                      float, float, float, float, float, float, float, float);
    const std::uint32_t* words;
    std::size_t count;
};
extern const Program kPrograms[];
extern const std::size_t kProgramCount;
// the function every jal calls: its results, and a register a callee may leave anything in
inline void callee(const eer::Q128& a0, const eer::Q128& a1, eer::Q128& v0, eer::Q128& v1, eer::Q128& t0) {
    v0.lo = a0.lo + 3 * a1.lo;
    v1.lo = a0.lo ^ a1.lo;
    t0.lo = 0x123456789abcdef0u;
}
}  // namespace RAC_PS2_NS
