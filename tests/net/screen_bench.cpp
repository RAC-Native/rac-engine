// The screen share's codec on real pictures (not in ctest): how good, how large, how long.
//   ffmpeg -i <a recording> -vf scale=480:272,fps=15 -pix_fmt rgba -f rawvideo pictures.raw
//   screen_bench pictures.raw 480 272 15 <kbit/s> [lost packets in 100] [out.raw]
// Built with -DRAC_SCREEN_LEARN (with codec.cpp) it ends with the odds a packet starts from: src/rac/screen/codec_odds.inc.
#include <rac/screen/codec.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace rac::screen;
#ifdef RAC_SCREEN_LEARN
namespace rac::screen {
extern uint64_t g_learn[172][2];
}
#endif

static double psnr(const Planes& a, const Planes& b) {
    double sum = 0;
    for (size_t i = 0; i < a.y.size(); ++i) sum += (a.y[i] - b.y[i]) * (a.y[i] - b.y[i]);
    return 10 * std::log10(255.0 * 255.0 / std::max(sum / static_cast<double>(a.y.size()), 0.01));
}

int main(int argc, char** argv) {
    if (argc < 6) return std::fprintf(stderr, "screen_bench <raw rgba> w h fps kbit/s [loss %%] [out.raw]\n"), 2;
    const int w = std::atoi(argv[2]), h = std::atoi(argv[3]), fps = std::atoi(argv[4]), kbps = std::atoi(argv[5]);
    const double loss = argc > 6 ? std::atof(argv[6]) / 100 : 0;
    std::FILE* f = std::fopen(argv[1], "rb");
    std::FILE* o = argc > 7 ? std::fopen(argv[7], "wb") : nullptr;
    if (!f) return 1;
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    Planes in;
    in.size(w, h);
    Encoder e;
    Decoder d;
    Packets out;
    std::mt19937 rng(7);
    double quality = 0, worst = 1e9, enc = 0, dec = 0;
    size_t bytes = 0, largest = 0, packets = 0;
    long bad_blocks = 0;
    int n = 0;
    using clock = std::chrono::steady_clock;
    std::vector<std::pair<std::vector<uint8_t>, uint16_t>> asked;  // (the damage told, two pictures later)
    while (std::fread(px.data(), 1, px.size(), f) == px.size()) {
        const auto t0 = clock::now();
        from_rgba(px.data(), w * 4, in);
        e.encode(in, static_cast<uint16_t>(w * 1000 / h), static_cast<size_t>(kbps) * 125 / fps, out);
        const auto t1 = clock::now();
        size_t size = 0;
        for (auto& p : out) {
            size += p.size() + 40;
            if (std::uniform_real_distribution<>(0, 1)(rng) >= loss) d.packet(p.data(), p.size());
        }
        const auto t2 = clock::now();
        enc += std::chrono::duration<double, std::milli>(t1 - t0).count();
        dec += std::chrono::duration<double, std::milli>(t2 - t1).count();
        bytes += size, packets += out.size(), largest = std::max(largest, size);
        int bad = 0;
        const auto& bits = d.damage(&bad);
        asked.push_back({bits, d.frame()});
        bad_blocks += bad;
        if (asked.size() > 3) {
            if (asked.front().first.empty()) e.refresh_all();
            else e.refresh(asked.front().first, asked.front().second);
            asked.erase(asked.begin());
        }
        if (loss == 0 && !(d.picture() == e.last())) return std::fprintf(stderr, "picture %d differs\n", n), 1;
        const double q = d.any() ? psnr(in, d.picture()) : 0;
        quality += q, worst = std::min(worst, q);
        if (o) {
            to_rgba(d.picture(), px.data(), w * 4);
            std::fwrite(px.data(), 1, px.size(), o);
        }
        ++n;
    }
    std::printf("%d pictures: %.2f dB (worst %.2f), %.0f kbit/s, largest %zu bytes, %.1f packets; encode %.2f ms, decode %.2f ms; wrong blocks %.1f%%\n", n,
                quality / n, worst, static_cast<double>(bytes) * 8 * fps / n / 1000, largest, static_cast<double>(packets) / n, enc / n, dec / n,
                100.0 * static_cast<double>(bad_blocks) / n / (w * h / 256));
#ifdef RAC_SCREEN_LEARN
    for (int i = 0; i < 170; ++i) {
        const double p = (g_learn[i][0] + 2.0) / (g_learn[i][0] + g_learn[i][1] + 4.0);
        std::printf("%d%s", std::min(2017, std::max(31, static_cast<int>(p * 2048))), i == 169 ? "\n" : i % 20 == 19 ? ",\n" : ", ");
    }
#endif
    return 0;
}
