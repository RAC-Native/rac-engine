#include "cases.h"
#include <rac/moby/private_words.h>
#include <rac/moby/layout.h>

#include <array>
#include <string>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

namespace {
using namespace moby;

template <class G, PrivateWord word, VariablesCheck check = VariablesCheck::None>
int compare(EeInterpreter& ee, Fingerprint* hash, uint32_t pc) {
    constexpr uint32_t m = 0x1800000;
    int bad = 0;
    for (unsigned i = 0; i < 4096; ++i) {
        const auto input = i % 8 ? m : 0u;
        const auto ptr = (i & 2) ? m + 0x100 : 0u;
        ee_write<uint16_t>(m + 0x34, (i * 193u & ~32u) | ((i & 1) << 5));
        ee_write(m + G::kVariables, ptr);
        for (unsigned k = 0; k <= 16; k += 4) ee_write(ptr + k, i * 3571428571u + k);
        uint32_t base = check == VariablesCheck::AfterFlags ? input : 0x1234;
        const auto result = moby_private_word<word, check>(Moby<G>(input), base);
        if (hash) {
            hash->add(result, base);
            continue;
        }
        ee.cpu().set32(3, 0x1234);
        if (!ee.call(pc, {input})) return 2;
        if (ee.cpu().r32(2) != result || ee.cpu().r32(check == VariablesCheck::AfterFlags ? 4 : 3) != base) ++bad;
    }
    if (!hash) std::printf("%06x: %d of 4096 differ\n", pc, bad);
    return bad != 0;
}

template <class G, bool guarded = false>
int run(EeInterpreter& ee, Fingerprint* hash, uint32_t target, uint32_t platform, uint32_t hit) {
    using enum VariablesCheck;
    using enum PrivateWord;
    return compare<G, Target, guarded ? BeforeFlags : None>(ee, hash, target) ||
           compare<G, Platform, guarded ? AfterFlags : None>(ee, hash, platform) ||
           compare<G, HitState>(ee, hash, hit);
}
}  // namespace

int main(int argc, char** argv) {
    init_memory();
    g_ee_null_is_ram = true;
    constexpr uint64_t expected[] = {0xb17ef3ab17e1478d, 0xb17ef3ab17e1478d, 0x5dd0e6a0e4583be1};
    return run_cases(argc, argv, expected, [](EeInterpreter& ee, int game, Fingerprint* hash) {
        if (game == 1) return run<moby::Rac1>(ee, hash, 0x25c338, 0x2603d0, 0x25c368);
        if (game == 2) return run<moby::Rac2>(ee, hash, 0x3148a0, 0x316d00, 0x3148d0);
        return run<moby::Rac3, true>(ee, hash, 0x440728, 0x449388, 0x445eb8);
    });
}
