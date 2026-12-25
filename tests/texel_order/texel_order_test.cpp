// tests/texel_order/texel_order_test.cpp: the order Deadlocked's discs keep their texels in (rac::formats::TexelOrder::Blocks) is what the GS
// makes of them: a picture sent to its memory as a CT32 one of half the sides, read back as T8. Both sides are the replica's addresses
// (rac/gs/gs_replica.h), so in_rows is checked against the machine's layout, not against another copy of itself; tests/formats/texels.cpp
// asks only which order is smoother, and a texel read twice in its neighbour's place is smoother still.
#include <rac/formats/level_core.h>
#include <rac/gs/gs_replica.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

int main() {
    using rac::gs::Gs;
    namespace formats = rac::formats;
    int failed = 0;
    for (const auto& [w, h] : {std::pair(16u, 16u), std::pair(32u, 16u), std::pair(16u, 32u), std::pair(32u, 32u), std::pair(64u, 32u), std::pair(32u, 64u), std::pair(64u, 64u),
                               std::pair(128u, 32u), std::pair(32u, 128u), std::pair(128u, 128u), std::pair(256u, 64u), std::pair(256u, 256u), std::pair(512u, 256u), std::pair(512u, 512u)}) {
        // the file's texels numbered, a byte of the number at a time
        std::vector<std::uint32_t> from(std::size_t{w} * h), memory(4u << 20, ~0u);
        for (int byte = 0; byte < 3; ++byte) {
            std::vector<std::uint8_t> file(from.size());
            for (std::size_t i = 0; i < file.size(); ++i) file[i] = static_cast<std::uint8_t>(i >> (8 * byte));
            const std::vector<std::uint8_t> rows = formats::in_rows(file.data(), w, h, formats::TexelOrder::Blocks);
            for (std::size_t i = 0; i < rows.size(); ++i) from[i] |= std::uint32_t{rows[i]} << (8 * byte);
        }
        // sent as CT32, w/2 x h/2, to a buffer as wide as its page rows ask
        const std::uint32_t bw = std::max(1u, (w / 2 + 63) / 64);
        for (std::uint32_t y = 0; y < h / 2; ++y)
            for (std::uint32_t x = 0; x < w / 2; ++x)
                for (std::uint32_t b = 0; b < 4; ++b) memory[Gs::addr32(0, bw, x, y) + b] = (y * (w / 2) + x) * 4 + b;
        std::size_t wrong = 0;
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x) wrong += from[std::size_t{y} * w + x] != memory[Gs::addr8(0, 2 * bw, x, y)];
        std::sort(from.begin(), from.end());
        const std::size_t missed = from.size() - static_cast<std::size_t>(std::unique(from.begin(), from.end()) - from.begin());
        std::printf("[texel_order] %u x %u: %zu of %zu texels from another place, %zu never read: %s\n", w, h, wrong, std::size_t{w} * h, missed, wrong == 0 && missed == 0 ? "ok" : "FAILED");
        failed += wrong != 0 || missed != 0;
    }
    std::printf("[texel_order] %s\n", failed == 0 ? "passed" : "FAILED");
    return failed != 0;
}
