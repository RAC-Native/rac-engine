// The fur's hairs as a volume (shells.h)
#include <rac/fur/shells.h>

#include <array>

namespace rac::fur {
namespace {

// orig: (none) — four random numbers 0..1 of a cell
std::array<float, 4> cell_random(uint32_t x, uint32_t y, uint32_t z) {
    uint32_t s = x * 73856093u ^ y * 19349663u ^ z * 83492791u ^ 0x9e3779b9u;
    std::array<float, 4> r{};
    for (float& v : r) {
        s = s * 747796405u + 2891336453u;
        uint32_t w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
        w = (w >> 22u) ^ w;
        v = static_cast<float>(w >> 8) / 16777215.0f;
    }
    return r;
}

}  // namespace

// orig: (none) — see shells.h
std::vector<uint8_t> hair_volume() {
    constexpr int kN = kVolume, kC = kVolumeCells;
    std::vector<std::array<float, 4>> cells(static_cast<size_t>(kC) * kC * kC);
    for (int z = 0; z < kC; ++z)
        for (int y = 0; y < kC; ++y)
            for (int x = 0; x < kC; ++x)
                cells[static_cast<size_t>((z * kC + y) * kC + x)] = cell_random(static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(z));
    const auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    std::vector<uint8_t> out(static_cast<size_t>(kN) * kN * kN * 4);
    size_t at = 0;
    for (int z = 0; z < kN; ++z)
        for (int y = 0; y < kN; ++y)
            for (int x = 0; x < kN; ++x, at += 4) {
                constexpr float kStep = static_cast<float>(kC) / static_cast<float>(kN);
                const float p[3] = {(static_cast<float>(x) + 0.5f) * kStep, (static_cast<float>(y) + 0.5f) * kStep, (static_cast<float>(z) + 0.5f) * kStep};
                const int c[3] = {static_cast<int>(p[0]), static_cast<int>(p[1]), static_cast<int>(p[2])};
                float best = 1e9f, id = 0.0f;
                for (int k = 0; k < 27; ++k) {
                    const int n[3] = {c[0] + k % 3 - 1, c[1] + k / 3 % 3 - 1, c[2] + k / 9 - 1};
                    const std::array<float, 4>& r = cells[static_cast<size_t>((((n[2] + kC) % kC) * kC + (n[1] + kC) % kC) * kC + (n[0] + kC) % kC)];
                    float d = 0.0f;
                    for (size_t i = 0; i < 3; ++i) {
                        const float e = p[i] - (static_cast<float>(n[i]) + 0.5f + (r[i] - 0.5f) * 0.7f);
                        d += e * e;
                    }
                    if (d < best) {
                        best = d;
                        id = r[3];
                    }
                }
                out[at] = byte(std::sqrt(best));
                out[at + 1] = byte(id);
                out[at + 2] = byte(cell_random(static_cast<uint32_t>(x) + 1000u, static_cast<uint32_t>(y), static_cast<uint32_t>(z))[1]);
                out[at + 3] = byte(cell_random(static_cast<uint32_t>(x) + 1000u, static_cast<uint32_t>(y), static_cast<uint32_t>((z + 1) % kN))[1]);
            }
    return out;
}

}  // namespace rac::fur
