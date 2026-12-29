// tests/anim: rac::anim's poses, per game.
//   pose_test <game>                                    the matrices' hash against the one recorded when the run below passed
//   pose_test <game> <image> <address> [jobs] [seed]     each job also by the original routine in the image, every matrix compared
//   append --short after seed to include keys for a longer skeleton and carry the work buffer between calls
//   pose_test speed [jobs]                               microseconds a pose
#include <rac/anim/pose.h>
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ps2_fpu.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
namespace {
uint32_t g_dma[0x100 / 4];
constexpr uint32_t kSpr = 0x70000000u, kToSpr = 0x1000d400u;
void to_spr(uint32_t from, uint32_t qwc, uint32_t& at) {
    for (uint32_t i = 0; i < qwc * 2; ++i, at += 8) ee_write<uint64_t>(kSpr + (at & 0x3fff), ee_read<uint64_t>(from + i * 8));
}
}  // namespace
std::string disc_boot_elf_path() { return {}; }
uint32_t hw_read32(uint32_t) { return 0; }  // (every transfer is over)
void hw_write32(uint32_t a, uint32_t v) {   // the one channel these routines use: memory to the scratchpad
    if (a < kToSpr || a >= kToSpr + 0x100) return;
    g_dma[(a - kToSpr) / 4] = v;
    if (a != kToSpr || (v & 0x100) == 0) return;
    uint32_t at = g_dma[0x80 / 4];
    if ((v & 4) == 0) return to_spr(g_dma[0x10 / 4], g_dma[0x20 / 4], at);
    for (uint32_t tag = g_dma[0x30 / 4];; tag += 16) {
        const uint32_t w = ee_read<uint32_t>(tag);
        to_spr(ee_read<uint32_t>(tag + 4), w & 0xffff, at);
        if ((w >> 28) == 0) return;
    }
}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
using math::Vec4;

namespace {

struct Random {
    uint64_t s;
    uint32_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        uint64_t x = s ^ (s >> 33);
        x *= 0xff51afd7ed558ccdull;
        return static_cast<uint32_t>(x >> 32);
    }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>((static_cast<uint64_t>(next()) * n) >> 32); }
    float real(float a, float b) { return a + (b - a) * (static_cast<float>(next() >> 8) / 16777216.0f); }
    bool chance(uint32_t percent) { return below(100) < percent; }
};

constexpr uint32_t kJob = 0x01e00000, kWork = kJob + 0x1000, kData = kJob + 0x4000;
uint32_t g_next;
uint32_t place(uint32_t bytes) {
    const uint32_t at = g_next;
    g_next += (bytes + 15) & ~15u;
    return at;
}
void put(uint32_t at, const Vec4& v) { ee_write<float>(at, v.x), ee_write<float>(at + 4, v.y), ee_write<float>(at + 8, v.z), ee_write<float>(at + 12, v.w); }
Vec4 rotation(Random& r) {
    if (r.chance(10)) return Vec4{0.0f, 0.0f, 0.0f, r.chance(50) ? 1.0f : -1.0f};
    const Vec4 q{r.real(-1.0f, 1.0f), r.real(-1.0f, 1.0f), r.real(-1.0f, 1.0f), r.real(-1.0f, 1.0f)};
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w) + 0.001f;
    return Vec4{q.x / l, q.y / l, q.z / l, q.w / l};
}
Vec4 point(Random& r, float size, float w) {
    const auto f = [&] { return r.chance(10) ? (r.chance(50) ? 0.0f : -0.0f) : r.chance(2) ? math::vu::flt(r.next()) : r.real(-size, size); };
    return Vec4{f(), f(), f(), w};
}
uint32_t joint_at(uint32_t j) { return kSpr + j * 0x40; }
// some of the joints, in any order
std::vector<uint32_t> some(Random& r, uint32_t n, uint32_t most) {
    std::vector<uint32_t> v(n);
    std::iota(v.begin(), v.end(), 0u);
    for (uint32_t i = n; i > 1; --i) std::swap(v[i - 1], v[r.below(i)]);
    v.resize(r.chance(30) ? 0 : r.below(std::min(n, most) + 1));
    return v;
}

void keyframe(Random& r, uint32_t to, uint32_t n, int k) {
    const std::vector<uint32_t> scales = some(r, n, n), moves = some(r, n, n);
    const uint32_t bytes = static_cast<uint32_t>(n * 8 + (scales.size() + moves.size()) * 8), at = place(bytes + 16);
    uint32_t p = at;
    for (uint32_t i = 0; i < n; ++i, p += 8) {
        const Vec4 q = rotation(r);
        for (uint32_t l = 0; l < 4; ++l) ee_write<int16_t>(p + l * 2, static_cast<int16_t>(r.chance(1) ? r.next() : static_cast<uint32_t>(static_cast<int32_t>((&q.x)[l] * 32767.0f))));
    }
    const auto list = [&](const std::vector<uint32_t>& joints, bool scale) {
        for (const uint32_t j : joints) {
            for (uint32_t l = 0; l < 3; ++l) ee_write<uint16_t>(p + l * 2, static_cast<uint16_t>(scale && r.chance(70) ? 0x1000 + r.below(0x400) : r.next()));
            ee_write<uint16_t>(p + 6, static_cast<uint16_t>(j | (scale && r.chance(60) ? 0x8000u : 0u)));
            p += 8;
        }
    };
    const uint32_t d = to + anim::job::kKey + 0x10u * static_cast<uint32_t>(k);
    ee_write<uint32_t>(d, at);
    ee_write<uint32_t>(d + 4, (bytes + 15) / 16);
    ee_write<uint16_t>(d + 8, static_cast<uint16_t>(p - at));
    list(scales, true);
    ee_write<uint16_t>(d + 12, static_cast<uint16_t>(p - at));
    ee_write<int16_t>(d + 14, static_cast<int16_t>(moves.size()));
    list(moves, false);
}

void make(Random& r, uint32_t fixed = 0) {
    g_next = kData;
    for (uint32_t a = kJob; a < kJob + 0x40; a += 4) ee_write<uint32_t>(a, 0);
    const uint32_t n = fixed != 0 ? fixed : r.chance(3) ? 0 : 1 + r.below(r.chance(10) ? 80 : 24);
    ee_write<int16_t>(kJob + 0x10, static_cast<int16_t>(n));
    ee_write<int16_t>(kJob + 0x12, r.chance(20) ? 0x400 : 0);
    if (n == 0) return;
    const uint32_t rest = place(n * 16), bind = place(n * 64);
    ee_write<uint32_t>(kJob + 0x18, rest), ee_write<uint32_t>(kJob + 0x1c, bind);
    for (uint32_t j = 0; j < n; ++j) {
        put(rest + j * 16, point(r, 400.0f, 0.0f));
        ee_write<uint32_t>(rest + j * 16 + 12, j == 0 || r.chance(10) ? 0 : joint_at(r.below(j)));
        for (uint32_t k = 0; k < 4; ++k) put(bind + j * 64 + k * 16, point(r, k == 3 ? 400.0f : 1.0f, k == 3 ? 1.0f : 0.0f));
    }
    keyframe(r, kJob, n, 0);
    if (fixed != 0 || r.chance(70)) {
        ee_write<float>(kJob + 4, r.chance(5) ? 1.0f : r.real(0.0001f, 1.0f));
        keyframe(r, kJob, n, 1);
    }
    for (uint32_t from = kJob + 8, i = r.below(3); i > 0; --i) {  // the channels
        const uint32_t c = place(0x20);
        std::vector<uint32_t> joints = some(r, n, 12);
        if (joints.empty()) joints.push_back(r.below(n));
        const uint32_t data = place(static_cast<uint32_t>(joints.size()) * 0x30);
        ee_write<uint32_t>(from, c);
        ee_write<uint16_t>(c + 2, static_cast<uint16_t>(joints.size()));
        ee_write<float>(c + 8, r.chance(10) ? 1.0f : r.real(0.0f, 1.0f));
        ee_write<uint32_t>(c + 0x10, data);
        ee_write<uint32_t>(from = c + 0x1c, 0);
        for (uint32_t k = 0; k < joints.size(); ++k) {
            put(data + k * 0x30, rotation(r));
            put(data + k * 0x30 + 0x10, point(r, 2.0f, r.chance(50) ? 0.0f : 1.0f));
            put(data + k * 0x30 + 0x20, point(r, 300.0f, 0.0f));
            ee_write<uint32_t>(data + k * 0x30 + 0x2c, joint_at(joints[k]));
        }
    }
    for (uint32_t from = kJob + 12, i = r.below(4); i > 0; --i) {  // the layers
        const uint32_t l = place(0x40);
        ee_write<uint32_t>(from, l);
        ee_write<uint32_t>(l, 0), ee_write<uint8_t>(l + 3, static_cast<uint8_t>(r.below(3)));
        ee_write<uint32_t>(l + 4, joint_at(r.below(n)));
        ee_write<uint32_t>(from = l + 8, 0);
        ee_write<float>(l + 12, r.real(0.0f, 1.0f));
        put(l + 0x10, rotation(r)), put(l + 0x20, point(r, 2.0f, 1.0f)), put(l + 0x30, point(r, 100.0f, 1.0f));
    }
}
// Some of the job's layers and channels' joints are not set yet (address 0). `drop`: those layers out of the list instead, which has to
// give the same pose. Returns how many.
int loosen(uint32_t mask, bool drop) {
    int loose = 0;
    for (uint32_t from = kJob + 12, l = ee_read<uint32_t>(from); l != 0; l = ee_read<uint32_t>(l + 8), mask >>= 1) {
        if ((mask & 1) == 0) {
            from = l + 8;
            continue;
        }
        ++loose;
        if (drop) ee_write<uint32_t>(from, ee_read<uint32_t>(l + 8));
        else ee_write<uint32_t>(l + 4, 0), from = l + 8;
    }
    return loose;
}
void loosen_channels(Random& r) {
    for (uint32_t c = ee_read<uint32_t>(kJob + 8); c != 0; c = ee_read<uint32_t>(c + 0x1c))
        for (uint32_t k = 0; k < ee_read<uint16_t>(c + 2); ++k)
            if (r.chance(20)) ee_write<uint32_t>(ee_read<uint32_t>(c + 0x10) + k * 0x30 + 0x2c, 0);
}
// Overrides without a joint: 500 jobs against the same ones without those layers; with the original too, their matrices against its own.
int loose_joints(int g, EeInterpreter* ee, uint32_t at, uint32_t gp) {
    static math::Mat4 with[anim::kMaxJoints], without[anim::kMaxJoints];
    const auto* spr = reinterpret_cast<const math::Mat4*>(ee_ram_ptr(kSpr));
    int wrong = 0, jobs = 0;
    Random r{77};
    while (jobs < 500) {
        make(r);
        const uint32_t mask = r.next();
        const bool channels = r.chance(50);
        if (channels && ee != nullptr) loosen_channels(r);
        if (ee_read<int16_t>(kJob + 0x10) == 0 || loosen(mask, false) == 0) continue;
        ++jobs;
        const int32_t n = anim::pose_joints(kJob, with);
        const size_t bytes = static_cast<size_t>(n) * sizeof(math::Mat4);
        bool same = true;
        if (ee != nullptr) {
            if (!ee->call(at, {kJob, kWork}, gp)) return std::printf("the original stopped: %s\n", ee->error().c_str()), 1;
            same = std::memcmp(spr, with, bytes) == 0;
        }
        loosen(mask, true);
        anim::pose_joints(kJob, without);
        if (!same || std::memcmp(with, without, bytes) != 0) ++wrong;
    }
    return std::printf("game %d: %d of %d poses with an override without a joint are wrong\n", g, wrong, jobs), wrong != 0;
}
// Deadlocked's: matrices made already, and the bind ones by columns
void make_bind(Random& r) {
    const uint32_t n = r.chance(3) ? 0 : 1 + r.below(r.chance(10) ? 112 : 24);
    ee_write<uint32_t>(kJob, n);
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t k = 0; k < 4; ++k) put(kData + j * 64 + k * 16, point(r, k == 3 ? 400.0f : 1.0f, k == 3 ? 1.0f : 0.0f));
        for (uint32_t k = 0; k < 3; ++k) put(kData + 0x4000 + j * 48 + k * 16, point(r, 1.0f, r.real(-400.0f, 400.0f)));
    }
}

constexpr uint64_t kExpected[5] = {0, 0x7305781143f3e62e, 0x7305781143f3e62e, 0x7305781143f3e62e, 0xfe0bc5a51ce95087};

uint64_t mix(uint64_t h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

void send_vu0(uint32_t mpg) {  // the program at `mpg` (its VIF code, then its words), as the game sends it
    const uint32_t n = (ee_read<uint32_t>(mpg) >> 16) & 0xff, chain = kJob - 0x1000;
    ee_write<uint64_t>(chain, (7ull << 28) | ((n * 8 + 8 + 15) / 16));
    ee_write<uint64_t>(chain + 8, 0);
    ee_write<uint32_t>(chain + 16, 0);
    for (uint32_t i = 0; i < n * 2 + 3; ++i) ee_write<uint32_t>(chain + 20 + i * 4, i <= n * 2 ? ee_read<uint32_t>(mpg + i * 4) : 0);
    ee_vif0_chain(chain, false);
}

}  // namespace

int main(int argc, char** argv) {
    init_memory();
    g_ee_null_is_ram = true;  // (as in the games: address 0 is memory)
    ps2fpu::enter_ee_rounding();  // (as the games run this code)
    if (argc > 1 && std::strcmp(argv[1], "speed") == 0) {
        Random r{5};
        static math::Mat4 out[anim::kMaxJoints];
        const int loops = argc > 2 ? std::atoi(argv[2]) : 20000;
        double us = 0.0;
        for (int job = 0; job < 20; ++job) {
            make(r, 40);
            const auto t = std::chrono::steady_clock::now();
            for (int i = 0; i < loops / 20; ++i) anim::pose_joints(kJob, out);
            us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count();
        }
        return std::printf("%.2f us a pose of 40 joints, two keyframes\n", us / loops), 0;
    }
    const int g = argc > 1 ? std::atoi(argv[1]) : 0;
    if (g < 1 || g > 4) return 2;
    const bool original = argc > 3;
    const int cases = argc > 4 ? std::atoi(argv[4]) : 500;
    const uint64_t seed = argc > 5 ? std::strtoull(argv[5], nullptr, 0) : 1;
    constexpr uint32_t kAt[5] = {0, 0x250fe0, 0x309128, 0x439e00, 0x589b60}, kGp[5] = {0, 0x166c00, 0x1aeff0, 0x1dc8b0, 0x22597f};
    const bool shorter = original && argc > 6 && std::strcmp(argv[6], "--short") == 0;
    EeInterpreter ee;
    if (original) {
        std::ifstream f(argv[2], std::ios::binary);
        std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
        const uint32_t to = static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 16));
        if (b.empty() || to + b.size() > kJob) return std::fprintf(stderr, "no image\n"), 2;
        std::memcpy(ee_ram_ptr(to), b.data(), b.size());
        if (g == 4) send_vu0(0x117a6c);
    }
    auto* spr = reinterpret_cast<math::Mat4*>(ee_ram_ptr(kSpr));
    std::vector<math::Mat4> mine(anim::kMaxJoints);
    uint64_t hash = 0xcbf29ce484222325ull;
    int wrong = 0;
    Random r{seed * 1000003 + (g == 4)};
    for (int c = 0; c < cases; ++c) {
        int32_t n = 0;
        if (g == 4) make_bind(r), n = anim::bind_pose(kData, kData + 0x4000, ee_read<int32_t>(kJob), mine.data());
        else {
            // Some jobs use keys for a longer skeleton. Include them only
            // against the interpreter, keeping the fixed hash corpus intact.
            if (shorter && c % 10 == 0) {
                make(r, 53);
                ee_write<int16_t>(kJob + anim::job::kCount, 41);
            } else {
                make(r);
            }
            n = shorter ? anim::pose_joints(kJob, mine.data(), kWork) : anim::pose_joints(kJob, mine.data());
        }
        const size_t bytes = static_cast<size_t>(n) * sizeof(math::Mat4);
        hash = mix(hash, mine.data(), bytes);
        if (!original) continue;
        const bool ran = g == 4 ? ee.call(kAt[g], {kData, kData + 0x4000, ee_read<uint32_t>(kJob)}, kGp[g]) : ee.call(kAt[g], {kJob, kWork}, kGp[g]);
        if (!ran) return std::printf("the original stopped: %s\n", ee.error().c_str()), 1;
        if (std::memcmp(spr, mine.data(), bytes) == 0) continue;
        if (++wrong > 4) continue;
        std::printf("job %d: %d joints, t %g, flags %x\n", c, n, static_cast<double>(ee_read<float>(kJob + 4)), static_cast<unsigned>(ee_read<uint16_t>(kJob + 0x12)));
        int shown = 0;
        for (size_t i = 0; i < bytes / 4 && shown < 8; ++i) {
            uint32_t a, b;
            std::memcpy(&a, reinterpret_cast<const char*>(mine.data()) + i * 4, 4), std::memcpy(&b, reinterpret_cast<const char*>(spr) + i * 4, 4);
            if (a != b) std::printf("   joint %zu row %zu lane %zu: %08x, the original's %08x\n", i / 16, i / 4 % 4, i % 4, a, b), ++shown;
        }
    }
    if (g != 4 && loose_joints(g, original ? &ee : nullptr, kAt[g], kGp[g]) != 0) return 1;
    std::printf("game %d: hash 0x%016" PRIx64 "\n", g, hash);
    if (original) return std::printf("game %d: %d of %d poses differ from the original's\n", g, wrong, cases), wrong != 0;
    if (hash != kExpected[g]) return std::printf("expected 0x%016" PRIx64 "\n", kExpected[g]), 1;
    return 0;
}
