// tests/sound/player_test.cpp: the sound player (src/rac/sound) without a game.
//   player_test voices                 made-up voices Run and Skipped beside each other
//   player_test limit                  RAC2's voice limit: whose voice a tone takes
//   player_test <heard|unheard> <bank> one real bank played by a fixed random script: a line with the hash of all the player
//                                      answered, and one with the hash of what it sounded like
// Built against another copy of the player too (run.sh): SOUND_TREE_RAC1 / _RAC2 / _RAC3 leave out what that one lacks.
#if defined(SOUND_TREE_RAC1) || defined(SOUND_TREE_RAC2) || defined(SOUND_TREE_RAC3)
#define SOUND_TREE
#endif
#include "game/sound/989snd/player.h"
#include "game/sound/989snd/util.h"
#include "game/sound/common/synth.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

namespace {
struct Random {  // (xorshift: the script's, the same for every copy)
    std::uint64_t s;
    std::uint32_t next() { return s ^= s << 13, s ^= s >> 7, s ^= s << 17, static_cast<std::uint32_t>(s >> 32); }
    int below(int n) { return static_cast<int>(next() % static_cast<std::uint32_t>(n)); }
    int in(int a, int b) { return a + below(b - a + 1); }
};
struct Hash {
    std::uint64_t h = 1469598103934665603ull;
    void add(const void* p, std::size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
    void add(std::int64_t v) { add(&v, sizeof v); }
};
// `blocks` of ADPCM, some that start a loop, some that end the sample or go round
std::vector<u16> sample(Random& r, int blocks) {
    std::vector<u16> s(static_cast<std::size_t>(blocks) * 8);
    for (int b = 0; b < blocks; ++b) {
        const bool end = b == blocks - 1 || r.below(40) == 0;
        s[static_cast<std::size_t>(b) * 8] = static_cast<u16>(r.below(16) | r.below(8) << 4 | (end ? 1 << 8 : 0) | (end && r.below(2) ? 1 << 9 : 0) | (r.below(12) == 0 ? 1 << 10 : 0));
        for (int i = 1; i < 8; ++i) s[static_cast<std::size_t>(b) * 8 + static_cast<std::size_t>(i)] = static_cast<u16>(r.next());
    }
    return s;
}

#if !defined(SOUND_TREE)
int voices() {
    Random r{0x9e3779b97f4a7c15ull};
    int wrong = 0, died = 0, at_edge = 0;
    for (int t = 0; t < 3000; ++t) {
        std::vector<u16> s = sample(r, r.in(2, 300));
        const auto kind = r.below(4) == 0 ? snd::Voice::AllocationType::Permanent : snd::Voice::AllocationType::Managed;
        auto a = std::make_shared<snd::Voice>(kind), b = std::make_shared<snd::Voice>(kind);
        const bool noise = r.below(8) == 0, none = r.below(16) == 0;
        const u16 pitch = static_cast<u16>(r.below(6) == 0 ? r.next() : r.in(0, 0x2000)), lo = static_cast<u16>(r.next()), hi = static_cast<u16>(r.next());
        for (auto& v : {a, b}) {
            v->SetSample(none ? nullptr : s.data());
            v->SetPitch(pitch), v->SetAsdr1(lo), v->SetAsdr2(hi), v->SetVolume(0x2000, 0x1000);
            if (noise) v->SetNoise(true, 20);
            v->KeyOn();
        }
        snd::Synth sa, sb;
        sa.AddVoice(a), sb.AddVoice(b);
        for (int step = 0; step < 60; ++step) {
            const int n = r.below(3) == 0 ? r.in(1, 3) : r.in(1, 200);
            for (int i = 0; i < n; ++i) sa.Tick();
            sb.Advance(n);
            const bool same = a->GetNax() == b->GetNax() && a->GetEnvx() == b->GetEnvx() && a->Dead() == b->Dead() && a.use_count() == b.use_count();
            if (!same && wrong++ < 5)
                std::printf("[sound] voice %d step %d: nax %u %u, envelope %d %d, dead %d %d, held %ld %ld\n", t, step, a->GetNax(), b->GetNax(), a->GetEnvx(), b->GetEnvx(), a->Dead(), b->Dead(),
                            a.use_count(), b.use_count());
            if (a->Dead() && a.use_count() == 2) ++at_edge;  // (dead at the last sample: still held)
            if (a.use_count() == 1) {
                ++died;
                break;
            }
            if (r.below(20) == 0) a->KeyOff(), b->KeyOff();
            if (r.below(40) == 0) {
                const u16 p = static_cast<u16>(r.in(0, 0x3fff));
                a->SetPitch(p), b->SetPitch(p);
            }
        }
    }
    std::printf("[sound] 3000 voices Run and Skipped: %d ended (%d at a step's last sample), %d times not the same\n", died, at_edge, wrong);
    return wrong != 0 || died == 0 || at_edge == 0 ? 1 : 0;
}
#endif

#if !defined(SOUND_TREE)
int limit() {
    std::vector<u16> s(16 * 8);
    s[0] = 0x400, s[15 * 8] = 0x300;  // (round and round)
    int wrong = 0;
    const auto expect = [&](bool ok, const char* what) { wrong += !ok, ok ? 0 : std::printf("[sound] limit: not so: %s\n", what); };
    const auto tone = [&](s8 priority) {
        snd::Tone t{};
        t.Priority = priority, t.Vol = 127, t.CenterNote = 60, t.MapHigh = 127, t.ADSR1 = 0x00ff, t.ADSR2 = 0x1fc0, t.Sample = reinterpret_cast<u8*>(s.data());
        return t;
    };
    snd::Tone least = tone(5), low = tone(10), mid = tone(50), high = tone(90);
    for (const int n : {0, 4}) {
        snd::Synth synth;
        snd::VoiceManager vm(synth);
        vm.SetVoiceLimit(n);
        const auto start = [&](snd::Tone& t, bool plays = true) {
            auto v = std::make_shared<snd::VagVoice>(t);
            v->basevol = {0x1000, 0x1000}, v->start_note = 60;
            const bool did = vm.StartTone(v);
            expect(did == plays && v->Dead() == !plays, "a tone plays or not");
            synth.Tick();
            return v;
        };
        auto a = start(mid), b = start(low), c = start(low), d = start(high);
        if (n == 0) {
            for (int i = 0; i < 100; ++i) start(low);
            expect(synth.Live() == 104 && !a->Dead() && !b->Dead(), "no limit: all play");
            continue;
        }
        auto e = start(mid);
        expect(b->Dead() && !c->Dead() && synth.Live() == 4, "the lowest priority, the oldest of two");
        auto f = start(low);
        expect(c->Dead() && !f->Dead(), "one of its own priority");
        a->KeyOff();
        auto g = start(mid);
        expect(a->Dead() && !f->Dead(), "one releasing first");
        start(least, false);
        expect(synth.Live() == 4 && !d->Dead() && !e->Dead() && !f->Dead() && !g->Dead(), "none below it: it does not play");
    }
    std::printf("[sound] the voice limit: %d wrong\n", wrong);
    return wrong != 0;
}
#endif

int bank(bool heard, const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::vector<u8> d((std::istreambuf_iterator<char>(f)), {});
    snd::Player p;
    const snd::BankHandle b = p.LoadBank(d);
    if (b == nullptr) return std::printf("not a bank\n"), 2;
    Random r{0x2545f4914f6cdd1dull};
#if !defined(SOUND_TREE_RAC2)
    p.SetMixerMode(0, 1);
    p.SetGroupVoiceRange(1, 24, 47), p.SetGroupVoiceRange(2, 24, 47);
    p.SetReverbMode(5, 0, 0), p.SetReverbDepth(0x3000, 0x3000);
#endif
#if defined(SOUND_RAC2) && !defined(SOUND_TREE_RAC2)
    p.SetVoiceLimit(48);
#endif
#if defined(SOUND_RAC3)
    const s32 duck[6] = {6, 0x3b, 0x6000, 0x8000, 0x18000, 0};
    p.SetDucker(0, duck);
#ifndef SOUND_TREE_RAC3
    p.SetGroupCurve(snd::VoiceManager::GroupCurve::SquaredGroup);
#endif
#endif
    // a stream's voice, for ever
    std::vector<u16> s = sample(r, 400);
    s[8 * 399] = 0x300, s[0] |= 0x400;
    auto stream = std::make_shared<snd::Voice>(snd::Voice::AllocationType::Permanent);
    stream->SetSample(s.data()), stream->SetPitch(0x0a00), stream->SetAsdr1(0x00ff), stream->SetAsdr2(0x1fc0), stream->SetVolume(0x1000, 0x1000);
    stream->KeyOn();
    p.SubmitVoice(stream);
    std::vector<u32> held;
    std::vector<snd::s16Output> out(800);
    Hash answers, sound;
    std::uint64_t ended = 0, loud = 0;
    int most = 0;
    std::uint32_t next = 0;
    double us = 0;
    constexpr int kFrames = 2400;  // (40 s)
    for (int frame = 0; frame < kFrames; ++frame) {
        if (r.below(4) == 0) {  // (every sound of the bank in its turn, then again)
            const u32 h = p.PlaySound(b, next++ % 260, r.in(0x100, 0x400), r.in(0, 359), 0, 0);
            answers.add(h);
            if (h != 0) held.push_back(h);
        }
        for (std::size_t i = 0; i < held.size();) {
            const u32 h = held[i];
            const bool on = p.SoundStillActive(h);
            answers.add(static_cast<std::int64_t>(h) << 1 | on);
            if (!on) {
                ++ended;
                held.erase(held.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            switch (r.below(60)) {
            case 0: p.StopSound(h); break;
            case 1: p.SetSoundVolPan(static_cast<s32>(h), r.in(0, 0x400), r.in(0, 359)); break;
            case 2: p.SetSoundPmod(static_cast<s32>(h), r.in(-0x600, 0x600)); break;
            case 3: p.SetSoundPBend(static_cast<s32>(h), r.in(-0x4000, 0x4000)); break;
#if !defined(SOUND_RAC2)  // (its driver's server has no such command)
            case 4: p.AutoPan(static_cast<s32>(h), r.in(0, 359), 0, 30, 4); break;
#endif
            case 5: p.PauseSound(static_cast<s32>(h)); break;
            case 6: case 7: case 8: p.ContinueSound(static_cast<s32>(h)); break;
            default: break;
            }
            ++i;
        }
        if (held.size() > 40) p.StopSound(held.front());
        if (r.below(200) == 0) p.SetMasterVolume(static_cast<u32>(r.below(7)), r.in(0, 0x400));
        if (r.below(900) == 0) p.StopAllSounds();
        const auto t0 = std::chrono::steady_clock::now();
#if !defined(SOUND_TREE)
        if (!heard) p.Advance(800);
        else
#endif
            p.Tick(out.data(), 800);
        us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        answers.add(p.ActiveSounds()), answers.add(stream->GetNax()), answers.add(stream->GetEnvx()), answers.add(p.GetTick());
#if defined(SOUND_RAC3)
        answers.add(p.TakeDuckChanges());
#endif
#if defined(SOUND_RAC2)
        answers.add(p.LiveVoices()), most = std::max(most, p.LiveVoices());
#endif
        if (heard) {
            sound.add(out.data(), out.size() * sizeof out[0]);
            for (const auto& o : out) loud += o.left > 1000 || o.left < -1000;
        }
    }
    answers.add(snd::Rand());  // (as many drawn)
    std::printf("answers %016llx ended %llu\n", static_cast<unsigned long long>(answers.h), static_cast<unsigned long long>(ended));
#if defined(SOUND_RAC2)
    std::printf("most voices %d\n", most);
#endif
    if (heard) std::printf("sound %016llx loud %llu\n", static_cast<unsigned long long>(sound.h), static_cast<unsigned long long>(loud));
    std::fprintf(stderr, "%.1f\n", us / kFrames);
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
#if !defined(SOUND_TREE)
    if (argc == 2 && std::strcmp(argv[1], "voices") == 0) return voices();
    if (argc == 2 && std::strcmp(argv[1], "limit") == 0) return limit();
#endif
    if (argc == 3) return bank(std::strcmp(argv[1], "heard") == 0, argv[2]);
    return 2;
}
