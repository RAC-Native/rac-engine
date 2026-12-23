// tests/sound/streams_test.cpp: rac::sound::Streams beside the streams a game has now (STREAMS_GAME 1, 2, 3: their snd989_stream.cpp), the
// same commands to both: what they answer, the times included, and what is heard, sample for sample.
//   streams_test <disc's image> <seconds> [<seed> [<a read's delay at most, us>]]
// The VAGs are the disc's, found by their header, and one of two channels made up here (RAC1's mods have such).
#include "game/sound/989snd/player.h"
#include "rac/sound/streams.h"
#include STREAMS_HEADER

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace old = RAC_PS2_NS;

namespace {
constexpr std::uint64_t kSector = 2048;
struct Random {
    std::uint64_t s;
    std::uint32_t next() { return s ^= s << 13, s ^= s >> 7, s ^= s << 17, static_cast<std::uint32_t>(s >> 32); }
    int below(int n) { return static_cast<int>(next() % static_cast<std::uint32_t>(n)); }
    int in(int a, int b) { return a + below(b - a + 1); }
};
std::ifstream g_file;  // the old copy's, and
std::uint64_t g_file_bytes = 0;
std::vector<std::uint8_t> g_made;  // after the disc's end
bool read_at(std::ifstream& f, std::uint64_t at, void* to, std::size_t n) {
    auto* out = static_cast<std::uint8_t*>(to);
    if (at >= g_file_bytes) {
        if (at - g_file_bytes + n > g_made.size()) return false;
        std::memcpy(out, g_made.data() + (at - g_file_bytes), n);
        return true;
    }
    const std::size_t k = static_cast<std::size_t>(std::min<std::uint64_t>(n, g_file_bytes - at));
    f.clear(), f.seekg(static_cast<std::streamoff>(at));
    if (!f.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(k))) return false;
    return k == n || read_at(f, at + k, out + k, n - k);
}
struct Found {
    std::uint64_t at;
    std::uint32_t size, rate;
};
std::vector<Found> vags(const std::string& path) {
    std::vector<Found> out;
    std::ifstream f(path, std::ios::binary);
    std::vector<char> b((64 << 20) + 64);
    for (std::uint64_t at = 0; at < g_file_bytes; at += 64 << 20) {
        f.clear(), f.seekg(static_cast<std::streamoff>(at));
        f.read(b.data(), static_cast<std::streamsize>(b.size()));
        const auto n = static_cast<std::size_t>(f.gcount());
        for (std::size_t i = 0; i + 64 <= n; i += 16) {
            if (std::memcmp(&b[i], "VAGp", 4) != 0) continue;
            const auto be = [&](std::size_t o) {
                const auto* p = reinterpret_cast<const std::uint8_t*>(&b[i + o]);
                return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
            };
            if (be(0xc) >= 64 && be(0xc) < 64u << 20 && be(0x10) >= 4000 && be(0x10) <= 48000) out.push_back({at + i, be(0xc), be(0x10)});
        }
    }
    return out;
}
double now_us() { return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

namespace RAC_PS2_NS {
bool g_snd989_trace = false;
bool disc_read(std::uint32_t lba, std::uint32_t sectors, void* dst) { return read_at(g_file, lba * kSector, dst, sectors * kSector); }
bool disc_read_ee(std::uint32_t, std::uint32_t, std::uint32_t) { return true; }
void disc_will_need(std::uint32_t, std::uint32_t) {}
}  // namespace RAC_PS2_NS

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string path = argv[1];
    g_file.open(path, std::ios::binary | std::ios::ate);
    if (!g_file) return std::printf("[streams] no disc\n"), 2;
    g_file_bytes = static_cast<std::uint64_t>(g_file.tellg()) / kSector * kSector;
    Random r{argc > 3 ? std::strtoull(argv[3], nullptr, 0) * 2 + 1 : 0x9e3779b97f4a7c15ull};
    const int delay = argc > 4 ? std::atoi(argv[4]) : 0;
    std::vector<Found> found = vags(path);
    const std::size_t on_disc = found.size();
#if STREAMS_GAME == 1
    {  // 3 s of two channels
        const std::uint32_t size = 24000 / 28 * 16 * 3;
        g_made.resize((0x30 + size * 2 + 0x1000 + kSector) / kSector * kSector);
        for (auto& b : g_made) b = static_cast<std::uint8_t>(r.next());
        for (std::size_t i = 0x30; i < g_made.size(); i += 16) g_made[i] = static_cast<std::uint8_t>(r.in(4, 12) | r.below(5) << 4);
        const std::uint8_t h[0x30] = {'V', 'A', 'G', 'p', 0, 0, 0, 4, 0, 0, 0, 0, 0, static_cast<std::uint8_t>(size >> 16), static_cast<std::uint8_t>(size >> 8), static_cast<std::uint8_t>(size),
                                      0, 0, 24000 >> 8, 24000 & 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};
        std::memcpy(g_made.data(), h, sizeof h);
        found.push_back({g_file_bytes, size, 24000});
    }
#endif
    if (found.empty()) return std::printf("[streams] no VAG\n"), 2;

    auto file = std::make_shared<std::ifstream>(path, std::ios::binary);
    auto slow = std::make_shared<Random>(Random{77});
    auto reader = std::make_shared<rac::sound::Reader>(rac::sound::StreamSource{[file, slow, delay](std::uint64_t at, void* to, std::size_t n) {
                                                                                   if (delay != 0) std::this_thread::sleep_for(std::chrono::microseconds(slow->below(delay)));
                                                                                   return read_at(*file, at, to, n);
                                                                               },
                                                                               g_file_bytes + g_made.size()});
    snd::Player was, is;
#if STREAMS_GAME == 3
    was.SetGroupCurve(snd::VoiceManager::GroupCurve::SquaredGroup), is.SetGroupCurve(snd::VoiceManager::GroupCurve::SquaredGroup);
    const rac::sound::StreamRules rules = rac::sound::kRac3Streams;
#elif STREAMS_GAME == 2
    rac::sound::StreamRules rules = rac::sound::kRac2Streams;
    rules.centre = 0;  // (its copy has no speakers but two)
#else
    const rac::sound::StreamRules rules = rac::sound::kRac1Streams;
#endif
    auto streams = std::make_unique<rac::sound::Streams>(reader, is, rules);
    static old::Snd989Streams* const theirs = old::snd989_streams(true);

    std::vector<std::uint32_t> handles;
    long commands = 0, plays = 0, queued = 0, pairs = 0, wrong = 0, heard = 0;
    double old_us = 0, new_us = 0, new_worst = 0, old_worst = 0;
    const auto differ = [&](const char* what, long a, long b, int frame) {
        if (wrong++ < 10) std::printf("[streams] at %.2f s: %s: %ld, here %ld\n", frame / 60.0, what, a, b);
    };
    int frame = 0;
    std::vector<s32> master(16, 0x400);
    const auto send = [&](std::uint32_t id, std::vector<std::uint32_t> w) {
        w.resize(8);
        std::int32_t a = 0, b = 0;
        const double t0 = now_us();
        const bool did = old::snd989_stream_command(theirs, was, id, w.data(), a);
        if (id == 0x16 || id == 0x17) old::snd989_stream_group_pause(theirs, w[0], id == 0x16);
        const double t1 = now_us();
        const bool does = streams->command(id, w.data(), b);
        const double t2 = now_us();
        old_us += t1 - t0, new_us += t2 - t1, old_worst = std::max(old_worst, t1 - t0), new_worst = std::max(new_worst, t2 - t1);
        ++commands;
        if (did != does) differ("a stream's command", did, does, frame);
        if (a != b) differ(("the answer to " + std::to_string(id)).c_str(), a, b, frame);
        return b;
    };
    const auto update = [&] {
        const double t0 = now_us();
        old::snd989_stream_update(theirs);
        const double t1 = now_us();
        streams->update();
        const double t2 = now_us();
        old_us += t1 - t0, new_us += t2 - t1, old_worst = std::max(old_worst, t1 - t0), new_worst = std::max(new_worst, t2 - t1);
    };
    send(0x2a, {7, 0xa000});
    const int frames = std::atoi(argv[2]) * 60;
    std::vector<snd::s16Output> x(800), y(800);
    std::vector<s16> xm(800 * 6), ym(800 * 6);
    for (; frame < frames; ++frame) {
        const auto handle = [&] { return handles.empty() || r.below(20) == 0 ? 0x04000000u | r.next() % 0x80004 : handles[static_cast<std::size_t>(r.below(static_cast<int>(handles.size())))]; };
        const auto vag = [&]() -> const Found& {  // the short ones oftener: their ends
            const Found* best = nullptr;
            for (int i = r.in(1, 6); i > 0; --i) {
                const Found& f = found[static_cast<std::size_t>(r.below(16) == 0 ? static_cast<int>(found.size()) - 1 : r.below(static_cast<int>(found.size())))];
                if (best == nullptr || f.size < best->size) best = &f;
            }
            return *best;
        };
        if (r.below(12) == 0) {
            const Found& f = vag();
            std::uint32_t second = 0;
            auto sector = static_cast<std::uint32_t>(f.at / kSector), offset = static_cast<std::uint32_t>(f.at % kSector);
#if STREAMS_GAME != 1
            if (r.below(3) == 0) {  // the right channel's: one at the same place in its sector
                const auto i = static_cast<std::size_t>(&f - found.data());
                for (std::size_t k = i + 1; k < std::min(found.size(), i + 50) && second == 0; ++k)
                    if (found[k].at % kSector == offset && found[k].rate == f.rate) second = static_cast<std::uint32_t>(found[k].at / kSector), ++pairs;
            }
#endif
            if (r.below(40) == 0) sector += 1;  // (most likely no VAG)
            const std::uint32_t after = r.below(4) == 0 ? handle() : 0;
            const auto flags = static_cast<std::uint32_t>((r.below(8) == 0 ? 1 : 0) | (r.below(3) == 0 ? 2 : 0) | (r.below(8) == 0 ? 4 : 0) | (after != 0 && r.below(2) ? 0x10 : 0));
            const std::int32_t h = send(0x2c, {sector, second, static_cast<std::uint32_t>(r.in(0, 0x400)) << 16 | offset, static_cast<std::uint32_t>(r.in(-2, 360)) << 16,
                                               static_cast<std::uint32_t>(f.at < g_file_bytes ? r.in(0, 8) : 3), after, flags});  // (two channels in front: not speech's group)
            if (h > 1) handles.push_back(static_cast<std::uint32_t>(h)), ++plays;
            else if (h == 1) ++queued;
            if (handles.size() > 9) handles.erase(handles.begin());
        }
        if (r.below(6) == 0) {
            switch (r.below(10)) {
            case 0: send(static_cast<std::uint32_t>(r.in(0x13, 0x14)), {handle()}); break;
            case 1: send(static_cast<std::uint32_t>(r.in(0x2d, 0x2e)), {handle()}); break;
            case 2: send(r.below(2) ? 0x15 : 0x2f, {r.below(3) ? handle() : 0}); break;
            case 3:
            case 4: send(0x21, {handle(), static_cast<std::uint32_t>(r.below(8)), static_cast<std::uint32_t>(r.in(-127, 0x500)), static_cast<std::uint32_t>(r.in(-1, 400))}); break;
            case 5: send(0x17, {0xffffffffu}); break;
            case 6: send(0x16, {1u << r.below(9)}), r.below(2) ? send(0x17, {0xffffffffu}) : 0; break;
            case 7:
                if (r.below(10) == 0) send(0x34, {});
                break;
            default: {
                const auto g = static_cast<std::uint32_t>(r.in(0, 8));
                const s32 v = r.below(4) == 0 ? 0x400 : r.in(-10, 0x500);
                was.SetMasterVolume(g, v), is.SetMasterVolume(g, v);
#if STREAMS_GAME == 3
                old::snd989_stream_group_volume(theirs, 1u << g);
#else
                old::snd989_stream_master_volume(theirs, g, v);
#endif
                const s32 set = std::clamp<s32>(v, 0, 0x400);
                if (STREAMS_GAME != 1 || master[g] != set) streams->group_volume(1u << g);  // (rac1's: nothing when it is the same)
                master[g] = set;
            }
            }
        }
        const std::vector<std::uint32_t> asked = handles;
        for (const std::uint32_t h : asked)
            for (const std::uint32_t id : {0x19u, 0x30u, 0x31u, 0x32u, 0x4fu}) send(id, {h});
        update();
        was.Tick(x.data(), 800, xm.data(), 6), is.Tick(y.data(), 800, ym.data(), 6);
        update();
#if STREAMS_GAME == 3
        old::snd989_stream_vsync(theirs);
#endif
        streams->vsync();
        for (const auto& s : y) heard += s.left != 0 || s.right != 0;
        if (std::memcmp(x.data(), y.data(), x.size() * sizeof x[0]) != 0) differ("not the same sound", 0, 0, frame);
        if (xm != ym) differ("not the same on six speakers", 0, 0, frame);
    }
    const int live = static_cast<int>(streams->list().size());
    streams.reset();
    std::vector<snd::s16Output> z(800);
    is.Tick(z.data(), 800);  // (the streams gone, their voices still with the player)
    std::printf("[streams] %zu VAGs on the disc; %d s, %ld commands: %ld plays (%ld pairs asked for), %ld queued, %d playing at the end, sound in %.0f %%: %ld differences\n", on_disc, frames / 60, commands,
                plays, pairs, queued, live, 100.0 * static_cast<double>(heard) / (frames * 800.0), wrong);
    std::printf("[streams] 1/60 s: %.1f us before (at worst %.0f), %.1f now (%.0f); the disc waited for %llu times\n", old_us / frames, old_worst, new_us / frames, new_worst,
                static_cast<unsigned long long>(reader->waits()));
    return wrong != 0 || plays == 0 ? 1 : 0;
}
