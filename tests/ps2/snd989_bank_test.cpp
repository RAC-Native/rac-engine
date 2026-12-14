// The length of a 989snd bank from its header (rac/ps2/snd989_bank.h). Arguments: real banks (none is in this repository),
// each measured as before the limit was there.
#include <rac/ps2/snd989_bank.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

static int g_bad = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "snd989_bank_test.cpp:%d: %s\n", __LINE__, #x), ++g_bad)))

static std::uint32_t end_of(const std::vector<std::uint32_t>& w) {
    return rac::ps2::snd989_bank_end([&](std::uint32_t k) { return k / 4 < w.size() ? w[k / 4] : 0u; });
}
// (the sums as they were, in 32 bits)
static std::uint32_t before(const std::vector<std::uint32_t>& w) {
    auto word = [&](std::uint32_t k) { return k / 4 < w.size() ? w[k / 4] : 0u; };
    std::uint32_t end = 8 + word(4) * 8;
    for (std::uint32_t i = 0; i < word(4) && i < 8; ++i) end = std::max(end, word(8 + i * 8) + word(12 + i * 8));
    return end;
}

int main(int argc, char** argv) {
    CHECK(end_of({3, 2, 0x18, 0x100, 0x118, 0x40}) == 0x158);
    CHECK(end_of({3, 0}) == 8);
    CHECK(end_of({3, 1, 0xfffff000u, 0x900}) == 0);   // (the audit's: 0xfffff900, whose sectors wrapped to none)
    CHECK(end_of({3, 1, 0xfffff000u, 0x1010}) == 0);  // (wraps to 16)
    CHECK(end_of({3, 0x20000001u}) == 0);             // (the chunks' own table wraps to 16)
    CHECK(end_of({3, 1, 0, rac::ps2::kSnd989BankMax}) == rac::ps2::kSnd989BankMax);
    CHECK(end_of({3, 1, 1, rac::ps2::kSnd989BankMax}) == 0);
    std::uint32_t most = 0;
    for (int i = 1; i < argc; ++i) {
        std::ifstream f(argv[i], std::ios::binary);
        const std::vector<char> b{std::istreambuf_iterator<char>(f), {}};
        std::vector<std::uint32_t> w(b.size() / 4);
        std::memcpy(w.data(), b.data(), w.size() * 4);
        CHECK(w.size() > 4 && end_of(w) != 0 && end_of(w) == before(w));
        most = std::max(most, end_of(w));
    }
    if (argc > 1) std::printf("%d real banks, the longest %u bytes\n", argc - 1, most);
    std::printf(g_bad == 0 ? "snd989 bank: all checks passed\n" : "snd989 bank: FAILED\n");
    return g_bad != 0;
}
