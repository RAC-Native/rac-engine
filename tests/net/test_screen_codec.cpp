// rac/screen/codec.h: what the decoder has is what the encoder says it has, picture after picture; every packet fits a message;
// the bytes follow what is asked; a lost packet's blocks are known and come right again once told; packets that are not an
// encoder's change nothing they should not, whatever is in them.
#include <rac/screen/codec.h>

#include <algorithm>
#include <cmath>
#include <random>

#include "check.h"

using namespace rac::screen;

namespace {

// a made-up game: a textured ground that turns, a sky, things that move over it, numbers in a corner
void scene(int t, Planes& p) {
    const auto tex = [](int x, int y) {
        uint32_t n = static_cast<uint32_t>(x >> 2) * 73856093u ^ static_cast<uint32_t>(y >> 2) * 19349663u;
        n = (n ^ (n >> 13)) * 0x5bd1e995u;
        return static_cast<int>((n >> 24) & 63);
    };
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            const int gx = x + t * 3;
            int v = y < p.h / 3 ? 180 - y : 70 + tex(gx, y) + ((gx / 32 + y / 32) & 1) * 30;
            const int dx = x - (p.w / 2 + static_cast<int>(60 * std::sin(t * 0.13))), dy = y - p.h * 2 / 3;
            if (dx * dx + dy * dy < 900) v = 220 - (dx * dx + dy * dy) / 12;
            if (y < 16 && x > p.w - 48) v = ((x / 4 + t / 10) ^ (y / 4)) & 1 ? 235 : 20;
            p.y[static_cast<size_t>(y) * p.w + x] = static_cast<uint8_t>(v);
        }
    for (int y = 0; y < p.h / 2; ++y)
        for (int x = 0; x < p.w / 2; ++x) {
            const size_t at = static_cast<size_t>(y) * (p.w / 2) + x;
            p.cb[at] = static_cast<uint8_t>(y < p.h / 6 ? 160 : 118);
            p.cr[at] = static_cast<uint8_t>(y < p.h / 6 ? 110 : 128 + (((x + t) / 24) & 7));
        }
}

double psnr(const Planes& a, const Planes& b) {
    double sum = 0;
    for (size_t i = 0; i < a.y.size(); ++i) sum += (a.y[i] - b.y[i]) * (a.y[i] - b.y[i]);
    return 10 * std::log10(255.0 * 255.0 / std::max(sum / static_cast<double>(a.y.size()), 0.01));
}

void test_same() {
    for (const auto& [w, h] : {std::pair{480, 272}, {320, 176}, {640, 272}, {64, 64}}) {
        Encoder e;
        Decoder d;
        Planes p;
        p.size(w, h);
        Packets out;
        size_t bytes = 0;
        const size_t each = static_cast<size_t>(w * h / 26);
        for (int t = 0; t < 60; ++t) {
            if (t < 40) scene(t, p);  // (then it stands still)
            e.encode(p, 1778, each, out);
            CHECK(!out.empty() && (out.back()[7] & kLast));
            bool whole = false;
            for (auto& k : out) {
                CHECK(k.size() <= kPacketSize);
                whole = d.packet(k.data(), k.size()) || whole;
                if (t >= 10 && t < 40) bytes += k.size();
            }
            CHECK(whole && d.picture() == e.last() && d.frame() == e.frame() && d.aspect() == 1778);
            int wrong = 0;
            d.damage(&wrong);
            CHECK(wrong == 0);
        }
        CHECK(d.lost() == 0 && d.refused() == 0);
        CHECK(bytes < each * 30 * 5 / 4);
        CHECK(psnr(p, d.picture()) > 32);
    }
}

// noise, the worst there is to code: the packets still fit, at the finest step too
void test_noise() {
    std::mt19937 rng(1);
    Encoder e;
    Decoder d;
    Planes p;
    p.size(160, 96);
    Packets out;
    for (int t = 0; t < 30; ++t) {
        for (auto* v : {&p.y, &p.cb, &p.cr})
            for (uint8_t& b : *v) b = static_cast<uint8_t>(t % 3 == 0 ? (rng() & 1 ? 255 : 0) : rng());
        e.encode(p, 1000, t < 15 ? 10'000'000 : 300, out);
        for (auto& k : out) {
            CHECK(k.size() <= kPacketSize);
            d.packet(k.data(), k.size());
        }
        CHECK(d.picture() == e.last());
    }
}

void test_loss() {
    std::mt19937 rng(3);
    Encoder e;
    Decoder d;
    Planes p;
    p.size(480, 272);
    Packets out;
    std::vector<std::pair<std::vector<uint8_t>, uint16_t>> told;
    for (int t = 0; t < 120; ++t) {
        scene(t, p);
        e.encode(p, 1778, 5000, out);
        std::shuffle(out.begin(), out.end(), rng);  // (and out of order)
        for (auto& k : out)
            if (t >= 90 || rng() % 10 != 0) {
                d.packet(k.data(), k.size());
                if (rng() % 20 == 0) d.packet(k.data(), k.size());  // twice
            }
        int wrong = 0;
        const auto& bits = d.damage(&wrong);
        // what is not marked is right, block by block
        if (d.any() && d.frame() == e.frame())
            for (int at = 0; at < 30 * 17; ++at)
                if (!((bits[static_cast<size_t>(at) / 8] >> (at % 8)) & 1))
                    for (int y = 0; y < 16; ++y) {
                        const auto row = static_cast<ptrdiff_t>((at / 30 * 16 + y) * 480 + at % 30 * 16);
                        if (!std::equal(d.picture().y.begin() + row, d.picture().y.begin() + row + 16, e.last().y.begin() + row)) {
                            CHECK(!"a wrong block not known as one");
                            return;
                        }
                    }
        told.push_back({bits, d.frame()});
        if (told.size() > 4) {  // four pictures later
            if (told.front().first.empty()) e.refresh_all();
            else e.refresh(told.front().first, told.front().second);
            told.erase(told.begin());
        }
    }
    CHECK(d.lost() > 10);
    CHECK(d.picture() == e.last());  // the last lost packet long ago: all is right again
    // one who has just come
    Decoder late;
    for (int t = 120; t < 124; ++t) {
        if (t == 122) e.refresh_all();
        scene(t, p);
        e.encode(p, 1778, 5000, out);
        for (auto& k : out) late.packet(k.data(), k.size());
        int wrong = 0;
        late.damage(&wrong);
        CHECK((wrong == 0) == (t >= 122));
    }
    CHECK(late.picture() == e.last());
}

void test_hostile() {
    std::mt19937 rng(9);
    Encoder e;
    Planes p;
    p.size(320, 176);
    std::vector<std::vector<uint8_t>> good;
    Packets out;
    for (int t = 0; t < 12; ++t) {
        scene(t, p);
        e.encode(p, 1778, 3000, out);
        good.insert(good.end(), out.begin(), out.end());
    }
    Decoder d;
    for (int i = 0; i < 30000; ++i) {
        std::vector<uint8_t> k = good[rng() % good.size()];
        const int how = static_cast<int>(rng() % 5);
        if (how == 0) k.resize(rng() % (k.size() + 1));
        else if (how == 1)
            for (int n = 0; n < 4; ++n) k[rng() % k.size()] = static_cast<uint8_t>(rng());
        else if (how == 2)
            for (size_t n = kHeaderSize; n < k.size(); ++n) k[n] = static_cast<uint8_t>(rng());
        else if (how == 3) k[rng() % kHeaderSize] ^= static_cast<uint8_t>(1u << (rng() % 8));
        else k[0] = static_cast<uint8_t>(rng()), k[1] = static_cast<uint8_t>(rng());
        d.packet(k.data(), k.size());
        const Planes& q = d.picture();
        if (q.w > kMaxWidth || q.h > kMaxHeight || q.y.size() != static_cast<size_t>(q.w) * q.h) {
            CHECK(!"a picture of a wrong size");
            return;
        }
    }
    PacketHeader h;
    CHECK(!read_header(good[0].data(), 11, h));
    std::vector<uint8_t> large(kPacketSize + 1, 0);
    CHECK(!read_header(large.data(), large.size(), h));
    // wrong words to an encoder
    for (int i = 0; i < 2000; ++i) {
        std::vector<uint8_t> bits(rng() % 300);
        for (uint8_t& b : bits) b = static_cast<uint8_t>(rng());
        e.refresh(bits, static_cast<uint16_t>(rng()));
    }
    e.encode(p, 1778, 3000, out);
    Decoder n;
    for (auto& k : out) n.packet(k.data(), k.size());
    CHECK(n.any());
}

void test_colours() {
    std::vector<uint8_t> in(64 * 32 * 4), back(in.size());
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            uint8_t* q = &in[static_cast<size_t>(y * 64 + x) * 4];
            const int c = x / 16;
            q[0] = c == 0 ? 220 : 40, q[1] = c == 1 ? 200 : 60, q[2] = c == 2 ? 230 : 50, q[3] = 255;
        }
    Planes p;
    p.size(64, 32);
    from_rgba(in.data(), 256, p);
    to_rgba(p, back.data(), 256);
    int worst = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            if (x % 16 >= 3 && x % 16 < 13)
                for (int k = 0; k < 3; ++k) worst = std::max(worst, std::abs(in[static_cast<size_t>(y * 64 + x) * 4 + k] - back[static_cast<size_t>(y * 64 + x) * 4 + k]));
    CHECK(worst <= 4);
    std::vector<uint8_t> half(32 * 16 * 4);
    scale_rgba(in.data(), 64, 32, half.data(), 32, 16);
    CHECK(half[0] == 220 && half[31 * 4] == 40 && half[3] == 255);
    int w = 0, h = 0;
    fit_size(1920, 1080, 480 * 270, w, h);
    CHECK(w == 480 && h == 272);
    fit_size(3440, 1440, 480 * 270, w, h);
    CHECK(w % 16 == 0 && h % 16 == 0 && w * h <= 480 * 270 * 11 / 10);
}

}  // namespace

int main() {
    test_colours();
    test_same();
    test_noise();
    test_loss();
    test_hostile();
    return finish("net_screen_codec");
}
