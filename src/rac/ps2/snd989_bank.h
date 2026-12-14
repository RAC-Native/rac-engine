// rac/ps2/snd989_bank.h: how long a 989snd bank is, from its header (the loaders of forms/iop). The header's words come from the
// disc, where a mod may have put its own, or from the game's memory: added up in 64 bits and refused past a limit, so that no
// sum of them can wrap into a small buffer.
#pragma once

#include <algorithm>
#include <cstdint>

namespace rac::ps2 {

// (a bank is loaded into the IOP's 2 MB and the SPU's 2 MB)
inline constexpr std::uint32_t kSnd989BankMax = 16u << 20;

// The end of the bank's last chunk; 0: not a bank. `word(k)`: the word k bytes from its start (0 where there is none)
template <class Word>
std::uint32_t snd989_bank_end(Word word) {
    const std::uint32_t chunks = word(4);
    std::uint64_t end = 8 + std::uint64_t{chunks} * 8;
    for (std::uint32_t i = 0; i < chunks && i < 8; ++i)
        end = std::max(end, std::uint64_t{word(8 + i * 8)} + word(12 + i * 8));
    return end <= kSnd989BankMax ? static_cast<std::uint32_t>(end) : 0;
}

}  // namespace rac::ps2
