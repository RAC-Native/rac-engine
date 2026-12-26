// rac/ps2/snd989_iop.cpp, group iop, rac3's form (acdd3f4; docs/a5.md "Groups")
// The IOP side of 989snd (see snd989_iop.h). The command ids are the IRX's table (RAC3's driver: 107 entries at
// 0x1d044 of the module 989snd_Library, at 0x102fd00 of the module package the boot unpacks); the ones rac1's driver
// has are the same ids (rac1-native-game's runtime/iop/snd989_iop.cpp matched them by how the game uses them):
//   0x11 play (bank, sound, vol, pan, pitch mod, pitch bend) -> the sound's handle, 0 if none
//   0x21 set (handle, flags 1 vol / 2 pan / 4 auto pan / 8 pitch mod / 0x10 pitch bend, vol, pan, pm, pb)
//        -> the handle while it plays, else 0
//   0x19 still playing (handle) -> the handle or 0;  0x13 / 0x14 pause / continue;  0x15 stop (handle);  0x16 / 0x17
//   pause / continue a group;  0x18 stop all;  0x09 master volume (group, vol);  0x0b playback mode (stereo / mono);
//   0x0d mixer mode;  0x10 auto reverb;  0x4e a group's voice range;  0x50 reverb;  0x51 pan mode;  0x06 unload bank
//   (handle);  0x08 resolve cross references
// What RAC3's driver adds (its handlers read by disassembly):
//   0x60 (0x17d8 -> 0x1bd48): a ducker {index, source group, target group mask, level, attack, release} (or off when the
//        second word is -1): while a sound of the source group plays, the target groups' volume goes down to the level
//        (snd::VoiceManager::SetDucker / DuckerTick). The game sends (0, 6, 0x3b, ..): group 6 ducks groups 0, 1, 3, 4, 5.
//   0x64 (0x5bc -> 0xd278): core 1's MMIX bits 0..1 set (1) or cleared (0): core 0's output into core 1's reverb.
// The VAG streams' commands (0x00, 0x2a..0x38, 0x4f; 0x13 / 0x14 / 0x15 / 0x19 / 0x21 on a stream handle) go to
// snd989_stream.cpp. Commands not matched yet answer 0 and are reported once. The loader: 0x57 the bank at an EE
// address, 3 the bank on the disc (sector, byte offset), 0x59 the bank in IOP memory -> its handle.
//
// The host's mirror (decision 13): the game's IOP records what it is given (each command's argument words and its
// reply, each bank loaded, the end of each batch, each vsync) into a queue the audio thread replays on a second 989snd.
// Played in the same order at the same vsyncs, the mirror's output is the game's IOP's, sample for sample
// (RAC3_IOP_VERIFY=1 compares them). When the game's thread stalls the audio thread renders the mirror alone
// (snd989_mirror_alone): its time then runs ahead of the game's, and the game's later commands reach it that much
// later, as they reached a PS2's IOP after a long EE frame. Its handles can then differ from the game's (a stream that
// ended while it ran alone frees its slot earlier): the commands' handles are translated (game -> mirror; equal until
// then).
#include <rac/ps2/snd989_iop.h>
#include <rac/core/env.h>

#include <rac/ps2/iop_ram.h>
#include <rac/ps2/snd989_bank.h>
#include <rac/ps2/snd989_stream.h>
#include <cstdint>  // (the game's movies: their functions declared below)
#include <rac/ps2/ns.h>  // (the game's disc: its functions declared below)
#include <rac/ps2/ee_memory.h>

#include "game/sound/989snd/player.h"
#include "game/sound/989snd/util.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace RAC_PS2_NS {

// (the game's: its disc, the game's runtime/kernel/disc.h)
bool disc_read(uint32_t lba, uint32_t sectors, void* dst);
// (the game's: its movies' sound, the game's runtime/ipu/movie_hw.h; group movie, later)
int movie_hw_audio_take(int16_t* dst, int frames);
void movie_hw_audio_add(int16_t* out, const int16_t* src, int frames, float gain_left, float gain_right);
void movie_hw_audio_add_f(float* out, int channels, const int16_t* src, int frames, float gain_left, float gain_right);


float g_snd989_gain = 1.0f;
bool g_snd989_trace = std::getenv(RAC_ENV("SND_TRACE")) != nullptr;
// (M26) the behaviour trace's view of the game's commands (snd989_set_command_hook)
Snd989CommandHook g_command_hook = nullptr;
void snd989_set_command_hook(Snd989CommandHook hook) { g_command_hook = hook; }
// (Deadlocked) the game's own module's commands, 0x4c / 0x68 (snd989_set_external); free_silent: Player::SetFreeSilent
Snd989External g_external = nullptr;
bool g_free_silent = false;
bool g_unheard = false;  // (snd989_set_unheard)
int g_voice_limit = 0;   // (snd989_set_voice_limit)

namespace {
constexpr int kArgWords = 36;  // (rac3's longest command, 0x2c, has 7; Deadlocked's 0x68 3 and its block's 32)
constexpr int kFrames = 800;   // 1/60 s at 48 kHz

// One IOP's 989snd: the game's, or the host's mirror.
struct Iop {
    explicit Iop(bool m) : mirror(m) {}
    bool mirror = false;
    std::unique_ptr<snd::Player> player;
    std::map<uint32_t, snd::BankHandle> banks;  // the handles the EE sees -> the driver's banks (the mirror: the game's handles)
    uint32_t next_bank = 0x00100000;
    std::map<uint32_t, uint64_t> bank_hash;  // (online, the game's IOP) each bank's bytes' FNV-1a hash (snd989_iop_net_table)
    std::set<uint32_t> reported;
    Snd989Streams* streams = nullptr;
    std::mutex render_lock;  // the player's lifetime against the renders
    std::map<uint32_t, uint32_t> handles;  // the mirror: the game's sound / stream handles -> its own
};
Iop& game() {
    static Iop i(false);
    return i;
}
Iop& mirror() {
    static Iop i(true);
    return i;
}

Snd989Sink g_sink = nullptr;
uint64_t g_vsyncs = 0;  // (the trace) the game's IOP's vsyncs
// (M20) what the game's IOP's vsync also renders for the sink (snd989_set_extras): the speakers (2: none, 6 / 8), the float mix
std::atomic<int> g_extra_channels{2};
std::atomic<bool> g_extra_hp{false};

bool trace() { return g_snd989_trace; }
// (testing) RAC3_SND_TRACE=2: with the questions about the streams and their answers
bool trace_asks() {
    static const bool on = [] {
        const char* e = std::getenv(RAC_ENV("SND_TRACE"));
        return e != nullptr && std::atoi(e) >= 2;
    }();
    return on;
}
// (testing) RAC3_MIRROR_CATCHUP=0: the mirror as before (a refused sound kept, its streams played on alone)
bool mirror_catch_up() {
    static const bool on = [] {
        const char* e = std::getenv(RAC_ENV("MIRROR_CATCHUP"));
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}

snd::BankHandle bank_of(Iop& io, uint32_t h) {
    const auto it = io.banks.find(h);
    return it == io.banks.end() ? nullptr : it->second;
}

// orig: (none) the IRX's command dispatch (its table 0x1d044), on the argument words copied from the EE
int32_t command(Iop& io, uint32_t id, const uint32_t* a) {
    snd::Player& p = *io.player;
    if (trace() && !io.mirror && id != 0x19 && id != 0x21 && id != 0x30 && id != 0x31 && id != 0x32 && id != 0x4f)
        std::fprintf(stderr, "[989snd] v%llu cmd 0x%x %08x %08x %08x %08x %08x %08x %08x\n", static_cast<unsigned long long>(g_vsyncs), id, a[0], a[1], a[2], a[3], a[4],
                     a[5], a[6]);
    {  // the VAG streams (snd989_stream): their commands and those on a stream handle
        std::scoped_lock lock(io.render_lock);
        int32_t r = 0;
        if (snd989_stream_command(io.streams, p, id, a, r)) {
            // (what the game asks a stream again and again: playing, played / length / left, started)
            if (trace_asks() && !io.mirror && (id == 0x19 || (id >= 0x30 && id <= 0x32) || id == 0x4f))
                std::fprintf(stderr, "[989snd] v%llu ask 0x%x %08x -> %d\n", static_cast<unsigned long long>(g_vsyncs), id, a[0], r);
            return r;
        }
        if (id == 0x16 || id == 0x17) snd989_stream_group_pause(io.streams, a[0], id == 0x16);
    }
    auto s = [&](int i) { return static_cast<int32_t>(a[i]); };
    switch (id) {
    case 0x11: {
        snd::BankHandle b = bank_of(io, a[0]);
        if (b == nullptr) return 0;
        return static_cast<int32_t>(p.PlaySound(b, a[1], s(2), s(3), s(4), s(5)));
    }
    case 0x21: {
        const uint32_t h = a[0];
        uint32_t f = a[1];
        if (!p.SoundStillActive(h)) return 0;
        if ((f & 6) == 6) f &= ~2u;
        if ((f & 3) != 0) p.SetSoundVolPan(static_cast<s32>(h), (f & 1) ? s(2) : snd::VOLUME_DONT_CHANGE, (f & 2) ? s(3) : snd::PAN_DONT_CHANGE);
        if ((f & 4) != 0) p.AutoPan(static_cast<s32>(h), s(3), 0, 0x1e, 4);  // (rac1's IRX 0xb4c4: snd_AutoPan(h, pan, 0, 30, 4))
        if ((f & 8) != 0) p.SetSoundPmod(static_cast<s32>(h), s(4));
        if ((f & 0x10) != 0) p.SetSoundPBend(static_cast<s32>(h), s(5));
        return static_cast<int32_t>(h);
    }
    case 0x19: return p.SoundStillActive(a[0]) ? s(0) : 0;
    case 0x13: p.PauseSound(s(0)); return 0;
    case 0x14: p.ContinueSound(s(0)); return 0;
    case 0x15: p.StopSound(a[0]); return 0;
    case 0x16: p.PauseAllSoundsInGroup(static_cast<u8>(a[0])); return 0;
    case 0x17: p.ContinueAllSoundsInGroup(static_cast<u8>(a[0])); return 0;
    case 0x18: p.StopAllSounds(); return 0;
    case 0x09: {
        p.SetMasterVolume(a[0], s(1));
        std::scoped_lock lock(io.render_lock);
        snd989_stream_group_volume(io.streams, a[0] < 32 ? 1u << a[0] : 0u);
        return 0;
    }
    case 0x0b: p.SetPlaybackMode(s(0)); return 0;
    case 0x0d: p.SetMixerMode(s(0), s(1)); return 0;
    case 0x10: p.AutoReverb(static_cast<s16>(s(1)), s(2), s(3)); return 0;
    case 0x4e: p.SetGroupVoiceRange(s(0), s(1), s(2)); return 0;
    case 0x50:
        p.SetReverbMode(s(1), s(3), s(4));
        p.SetReverbDepth(static_cast<s16>(s(2)), static_cast<s16>(s(2)));
        return 0;
    case 0x51: return 0;  // snd_SetPanMode
    case 0x60: {          // a ducker (0x17d8): the record's words, or off (its second word -1)
        const s32 rec[6] = {s(1), s(2), s(3), s(4), s(5), s(6)};
        p.SetDucker(s(0), s(1) == -1 ? nullptr : rec);
        return 0;
    }
    case 0x64: p.SetCore0Reverb(a[0] != 0); return 0;  // (0xd278: core 1's MMIX bits 0..1)
    case 0x06: {
        snd::BankHandle b = bank_of(io, a[0]);
        if (b != nullptr) p.UnloadBank(b);
        io.banks.erase(a[0]);
        io.bank_hash.erase(a[0]);
        return 0;
    }
    case 0x08: return 0;  // banks reference no others here
    case 0x4c:  // (a game's own module registered with the driver: its function, 5 words; 0x68 the same, a block in the buffer)
    case 0x68:
        if (g_external != nullptr) return io.mirror ? 0 : g_external(id, a);
        [[fallthrough]];
    default:
        if (!io.mirror && io.reported.insert(id).second)
            std::fprintf(stderr, "[989snd] command 0x%x not handled (args %08x %08x %08x %08x)\n", id, a[0], a[1], a[2], a[3]);
        return 0;
    }
}

// ---- the record for the mirror (written by the game's thread, read by the audio thread) ----

struct Op {
    enum Kind : uint8_t { Cmd, Bank, Batch, Vsync, NetReset } kind = Cmd;
    std::vector<std::pair<uint32_t, uint32_t>> rekey;  // NetReset: the game's bank handles, before -> after
    uint32_t id = 0;
    uint32_t w[kArgWords] = {};
    int32_t reply = 0;
    std::shared_ptr<std::vector<u8>> bank;  // Bank: its bytes (w[0] its handle)
    std::vector<int16_t> movie;             // Vsync: the movie's raw samples
    float gl = 1.0f, gr = 1.0f;
    std::vector<int16_t> game_pcm;  // Vsync, RAC3_IOP_VERIFY: the game's mix
};
Op op_of(Op::Kind k) {
    Op op;
    op.kind = k;
    return op;
}
struct Record {
    std::atomic<bool> on{false};
    std::mutex m;
    std::condition_variable cv;
    std::deque<Op> ops;
    int vsyncs = 0;  // the Vsync ops queued
    std::atomic<double> speed{1.0};      // (snd989_mirror_set_speed)
    std::atomic<uint64_t> left_out{0};   // the vsyncs not queued for it
    // the audio thread's counters
    uint64_t rendered = 0, alone = 0, verify_equal = 0, verify_differ = 0, verify_first_differ = 0;
    bool verify = std::getenv(RAC_ENV("IOP_VERIFY")) != nullptr;
} g_rec;

void record(Op&& op) {
    {
        std::scoped_lock lock(g_rec.m);
        if (op.kind == Op::Vsync) ++g_rec.vsyncs;
        g_rec.ops.push_back(std::move(op));
    }
    g_rec.cv.notify_one();
}

// orig: (none) with the game over x1.00, whether this vsync of the game (its thread) is not queued: as many as leave 60 a second
bool vsync_left_out() {
    static double owed = 0.0;
    const double speed = g_rec.speed.load(std::memory_order_relaxed);
    if (speed <= 1.0) {
        owed = 0.0;
        return false;
    }
    owed += 1.0 - 1.0 / speed;
    if (owed < 1.0) return false;
    owed -= 1.0;
    return true;
}

// The mirror's command: the game's handles translated to its own (equal until it ran alone). The commands that only
// read (0x19, 0x30..0x32, 0x4f) and those whose effect is the EE's (0x00 the status word, 0x38 a disc read into the
// EE's RAM, 0x36 / 0x37 the reader's waits) change nothing in the mirror: skipped.
// orig: (none) decision 13
void mirror_command(Op& op) {
    Iop& m = mirror();
    auto tr = [&](uint32_t& h) {  // false: a handle the mirror has no sound for
        const auto it = m.handles.find(h);
        if (it != m.handles.end()) h = it->second;
        return h != 0;
    };
    uint32_t* w = op.w;
    const uint32_t queued_to = w[5];
    switch (op.id) {
    case 0x00: case 0x19: case 0x30: case 0x31: case 0x32: case 0x36: case 0x37: case 0x38: case 0x4f: return;
    case 0x4c: case 0x68:  // (the game's own module: the banks it loads are recorded by bank_load)
        if (g_external != nullptr) return;
        break;
    case 0x13: case 0x14: case 0x15: case 0x21: case 0x2d: case 0x2e: case 0x2f:
        if (!tr(w[0])) return;
        break;
    case 0x2c:  // play / queue after a stream: the stream the mirror has for it (else one it cannot find)
        if (w[5] != 0 && !tr(w[5])) w[5] = 0x04ff0000u;
        break;
    default: break;
    }
    const int32_t r = command(m, op.id, w);
    const uint32_t gr = static_cast<uint32_t>(op.reply), mr = static_cast<uint32_t>(r);
    if (op.id == 0x11 && gr != 0) m.handles[gr] = mr;
    // A sound the game's IOP did not start (its reply 0: the sound's instance limit, its older instances still playing there)
    // that the mirror started (they ended earlier here, the mirror having run alone): the game never stops it nor moves its
    // volume, so a looped one would sound on at its first volume until everything is stopped (a death, a level). Not kept.
    if (op.id == 0x11 && gr == 0 && mr != 0 && mirror_catch_up()) {
        m.player->StopSound(mr);
        static uint64_t n = 0;
        const uint64_t k = ++n;
        if ((k & (k - 1)) == 0) std::fprintf(stderr, "[989snd] mirror: %llu sounds the game did not start, stopped\n", static_cast<unsigned long long>(k));
    }
    if (op.id == 0x2c) {
        if (snd989_is_stream_handle(gr)) m.handles[gr] = mr;
        else if (gr == 1 && queued_to != 0 && snd989_is_stream_handle(mr)) m.handles[queued_to] = mr;  // (queued for the game, a new stream here)
    }
    if (m.handles.size() > 4096) {  // (the sound handles only grow) the ones whose sound is over; then, if still too many, the oldest
        for (auto it = m.handles.begin(); it != m.handles.end();)
            it = !snd989_is_stream_handle(it->first) && !m.player->SoundStillActive(it->second) ? m.handles.erase(it) : std::next(it);
        while (m.handles.size() > 4096) m.handles.erase(m.handles.begin());
    }
}

// orig: (none) one recorded op applied to the mirror (the audio thread)
void mirror_apply(Op& op) {
    Iop& m = mirror();
    switch (op.kind) {
    case Op::Cmd: mirror_command(op); break;
    case Op::Bank: {
        std::vector<u8> d = *op.bank;  // (the driver keeps its own copy)
        snd::BankHandle b = m.player->LoadBank(d);
        if (b != nullptr) m.banks[op.w[0]] = b;
        break;
    }
    case Op::Batch: {
        std::scoped_lock lock(m.render_lock);
        snd989_stream_update(m.streams);
        break;
    }
    case Op::Vsync: break;
    case Op::NetReset: {  // (snd989_iop_net_reset: the mirror's banks under the game's new handles, its sounds stopped)
        std::scoped_lock lock(m.render_lock);
        if (!m.player) break;
        std::map<uint32_t, snd::BankHandle> banks;
        for (const auto& [before, after] : op.rekey) {
            const auto it = m.banks.find(before);
            if (it != m.banks.end()) banks[after] = it->second, m.banks.erase(it);
        }
        for (const auto& [h, b] : m.banks) m.player->UnloadBank(b);
        m.banks = std::move(banks);
        m.player->StopAllSounds();
        if (m.streams != nullptr) snd989_stream_stop_all(m.streams);
        m.handles.clear();
        break;
    }
    }
}

// orig: (none) 1/60 s of an IOP's output: the voices' mix, then its streams' reader (the halves played refilled) and
// the voices of the groups whose duck moved given their volume again. `out` null (Deadlocked's): nobody listens, the same 1/60 s
// without the mix (Player::Advance: every answer the game gets is the same, tests/sound). (M20, rac1's) `multi`: also the 5.1 / 7.1 speakers'
// output (`channels` 6 / 8 per frame; Synth::Tick), else nullptr; `hp` / `hp_multi`: also the high-precision mix's (float,
// stereo / `channels` per frame), else nullptr. The extras change nothing of the driver's state or of `out`.
void render(Iop& io, int16_t* out, int frames, int16_t* multi = nullptr, int channels = 2, float* hp = nullptr, float* hp_multi = nullptr) {
    std::scoped_lock lock(io.render_lock);
    if (multi == nullptr && hp_multi == nullptr) channels = 2;
    if (!io.player) {
        if (out != nullptr) std::memset(out, 0, static_cast<size_t>(frames) * 4);
        if (multi != nullptr) std::memset(multi, 0, static_cast<size_t>(frames * channels) * 2);
        if (hp != nullptr) std::fill(hp, hp + frames * 2, 0.0f);
        if (hp_multi != nullptr) std::fill(hp_multi, hp_multi + frames * channels, 0.0f);
        return;
    }
    if (out != nullptr) io.player->Tick(reinterpret_cast<snd::s16Output*>(out), frames, multi, channels, hp, hp_multi);
#if defined(RAC_SOUND_PLAYER)
    else io.player->Advance(frames);
#else  // (rac3's own 989snd has no Advance: the mix made and dropped, the same answers)
    else {
        static thread_local std::vector<int16_t> dropped;
        dropped.resize(static_cast<size_t>(frames) * 2);
        io.player->Tick(reinterpret_cast<snd::s16Output*>(dropped.data()), frames, multi, channels, hp, hp_multi);
    }
#endif
    if (const uint32_t ducked = io.player->TakeDuckChanges(); ducked != 0) {
        snd989_stream_group_volume(io.streams, ducked);
        static uint64_t logged = ~0ull;  // (the trace: a ducker moving, once a vsync)
        if (trace() && !io.mirror && logged != g_vsyncs) std::fprintf(stderr, "[989snd] v%llu groups %#x ducked\n", static_cast<unsigned long long>(g_vsyncs), ducked);
        logged = g_vsyncs;
    }
    snd989_stream_update(io.streams);
    const float gain = g_snd989_gain;
    if (gain != 1.0f) {
        auto scale = [gain](int16_t* b, int n) {
            for (int i = 0; i < n; ++i) {
                const float v = static_cast<float>(b[i]) * gain;
                b[i] = static_cast<int16_t>(std::clamp(v, -32768.0f, 32767.0f));
            }
        };
        if (out != nullptr) scale(out, frames * 2);
        if (multi != nullptr) scale(multi, frames * channels);
        auto scale_f = [gain](float* b, int n) {
            for (int i = 0; i < n; ++i) b[i] *= gain;
        };
        if (hp != nullptr) scale_f(hp, frames * 2);
        if (hp_multi != nullptr) scale_f(hp_multi, frames * channels);
    }
}

// orig: (none) (M20, rac1's) the movie's sound in a 5.1 / 7.1 output: on the front left / right (its stereo mix's samples)
void movie_add_multi(int16_t* multi, int channels, const int16_t* movie, int movie_frames, float gl, float gr) {
    int16_t st[kFrames * 2] = {};
    const int n = std::min(movie_frames, kFrames);
    movie_hw_audio_add(st, movie, n, gl, gr);
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < 2; ++c) {
            int16_t& o = multi[i * channels + c];
            o = static_cast<int16_t>(std::clamp(o + st[i * 2 + c], -32768, 32767));
        }
}

// orig: (none) (M20) the movie's samples added to the extras an IOP rendered (as to its s16 mix)
void movie_add_extras(int16_t* multi, int channels, float* hp, float* hp_multi, const int16_t* movie, int movie_frames, float gl, float gr) {
    if (movie_frames <= 0) return;
    const int n = std::min(movie_frames, kFrames);
    if (multi != nullptr) movie_add_multi(multi, channels, movie, n, gl, gr);
    if (hp != nullptr) movie_hw_audio_add_f(hp, 2, movie, n, gl, gr);
    if (hp_multi != nullptr) movie_hw_audio_add_f(hp_multi, channels, movie, n, gl, gr);
}

// The movie's sound at the volume the driver gives a stream's voices with volume 127, pan 0, in the group's master
// volume (the movie player's voices, rac1-native-game's IRX 0xa2c0: group 5). *Hypothesis* for RAC3: the same group;
// its EE player (0x3a8d80..) is host code here (src/game/lib/libmovie.h), which sends no sound command.
// orig: (none) the IRX's volumes of the movie's voices
void movie_gain(float& left, float& right) {
    Iop& io = game();
    left = right = 1.0f;
    if (!io.player) return;
    const int32_t v = 127 * 258;  // (snd_MakeVolume of volume 127)
    const snd::VolPair pan = snd::normalPanTable[90];
    const int16_t l = io.player->AdjustVolToGroup(static_cast<int16_t>(pan.left * v / 0x3fff), 5) >> 1;
    const int16_t r = io.player->AdjustVolToGroup(static_cast<int16_t>(pan.right * v / 0x3fff), 5) >> 1;
    // (the SPU2's non-sweep voice volume: register << 1, / 0x8000; then the voices' envelope: the stream voices' ADSR
    // 0x000f / 0x1fc0, attack to 0x7fff, then one decay step of shift 0, -16384 * level / 0x8000, before the sustain
    // level 0x8000 is reached: it holds at 0x3fff, as the synth's ADSR and the SPU2's do, half the attack's level)
    constexpr float kAdsr = static_cast<float>(0x3fff) / 32768.0f;
    left = static_cast<float>(l) / 16384.0f * kAdsr;
    right = static_cast<float>(r) / 16384.0f * kAdsr;
}

// The command server: 0x4d a batch (word 0 the count, then u16 id, u16 size, the data padded to words), its replies
// [-1, results..., -1]; any other function one command, reply [-1, r, -1].
// orig: (none) the IRX's RPC server (the EE's client 0x13c578: 0x13b8b0 / 0x13b818 wait for both -1)
void cmd_server(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t) {
    Iop& io = game();
    send &= 0x1fffffffu;
    recv &= 0x1fffffffu;
    const bool rec = g_rec.on.load(std::memory_order_relaxed);
    struct Refill {  // the streams' reader after the call (each frame's batch)
        Iop& io;
        bool rec;
        ~Refill() {
            {
                std::scoped_lock lock(io.render_lock);
                snd989_stream_update(io.streams);
            }
            if (rec) record(op_of(Op::Batch));
        }
    } refill{io, rec};
    // one command: its argument words copied from the EE's buffer, run, recorded with its reply
    auto one = [&](uint32_t id, uint32_t at) {
        Op op;
        op.id = id;
        // no send buffer: RAC2 sends 0x18 (StopAllSounds) with none
        for (uint32_t i = 0; i < kArgWords; ++i) op.w[i] = at != 0 ? ee_read<uint32_t>(at + i * 4) : 0;
        op.reply = command(io, id, op.w);
        const int32_t r = op.reply;
        if (g_command_hook != nullptr) g_command_hook(id, op.w, r);
        if (rec) record(std::move(op));
        return r;
    };
    if (fno == 0x4d) {
        const uint32_t n = ee_read<uint32_t>(send);
        uint32_t p = send + 4;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t id = ee_read<uint16_t>(p), size = ee_read<uint16_t>(p + 2);
            ee_write<uint32_t>(recv + 4 + i * 4, static_cast<uint32_t>(one(id, p + 4)));
            p += 4 + ((size + 3) & ~3u);
        }
        ee_write<uint32_t>(recv, 0xffffffffu);
        ee_write<uint32_t>(recv + 4 + n * 4, 0xffffffffu);
        return;
    }
    ee_write<uint32_t>(recv + 4, static_cast<uint32_t>(one(fno, send)));
    ee_write<uint32_t>(recv, 0xffffffffu);
    ee_write<uint32_t>(recv + 8, 0xffffffffu);
}

// A bank handed to the driver (a 989snd file: type, chunk count, {offset, size} per chunk): its handle, 0 when it is
// not a bank. Recorded for the mirror.
uint32_t bank_load(std::vector<u8> d, const char* where, uint32_t at) {
    Iop& io = game();
    snd::BankHandle b = io.player->LoadBank(d);  // the driver keeps its own copy
    if (b == nullptr) {
        std::fprintf(stderr, "[989snd] no bank at %s 0x%08x\n", where, at);
        return 0;
    }
    const uint32_t handle = io.next_bank++;
    io.banks[handle] = b;
    {
        uint64_t h = 0xcbf29ce484222325ull;  // (online: the bank known by its bytes, snd989_iop_net_table)
        for (const u8 c : d) h = (h ^ c) * 0x100000001b3ull;
        io.bank_hash[handle] = h;
    }
    if (trace()) {
        uint32_t chunk0 = 0, chunks = 0;
        char magic[5] = {};
        if (d.size() >= 16) std::memcpy(&chunks, &d[4], 4), std::memcpy(&chunk0, &d[8], 4);
        if (chunk0 + 4 <= d.size()) std::memcpy(magic, &d[chunk0], 4);
        std::fprintf(stderr, "[989snd] bank %08x loaded from %s 0x%08x (%zu bytes, %s, %u chunks)\n", handle, where, at, d.size(), magic, chunks);
    }
    if (g_rec.on.load(std::memory_order_relaxed)) {
        Op op = op_of(Op::Bank);
        op.w[0] = handle;
        op.bank = std::make_shared<std::vector<u8>>(std::move(d));
        record(std::move(op));
    }
    return handle;
}

// The loader: 0x57 the bank at the EE address in the send buffer (snd_BankLoadFromEE: the level's banks, from its
// WAD in EE memory); 3 the bank on the disc at the sector and byte offset in the send buffer (snd_BankLoadByLoc, the
// front end's bank); 0x59 the bank in IOP memory (snd_BankLoadFromIOP, put there by SIF DMA); its handle to the receive
// buffer, 0 when it is not a bank.
// orig: (none) the IRX's loader server
void loader_server(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t) {
    send &= 0x1fffffffu;
    recv &= 0x1fffffffu;
    uint32_t handle = 0;
    auto word = [](uint32_t a) { return ee_read<uint32_t>(a); };
    if (fno == 3) {
        const uint32_t lsn = word(send), off = word(send + 4);
        std::vector<u8> head(2048 * 2);
        if (disc_read(lsn + off / 2048, 2, head.data())) {
            const uint32_t o = off % 2048;
            const uint32_t end = ::rac::ps2::snd989_bank_end([&](uint32_t k) {
                uint32_t v = 0;
                if (o + k + 4 <= head.size()) std::memcpy(&v, &head[o + k], 4);
                return v;
            });
            std::vector<u8> all(((o + end + 2047) / 2048) * 2048);
            if (end == 0) std::fprintf(stderr, "[989snd] no bank at sector 0x%08x\n", lsn);
            else if (disc_read(lsn + off / 2048, static_cast<uint32_t>(all.size() / 2048), all.data()))
                handle = bank_load(std::vector<u8>(all.begin() + o, all.begin() + o + end), "sector", lsn);
        }
    } else if (fno == 0x57) {
        const uint32_t addr = word(send) & 0x1fffffffu;
        const uint32_t end = ::rac::ps2::snd989_bank_end([&](uint32_t k) { return word(addr + k); });
        std::vector<u8> d(end);
        for (uint32_t i = 0; i < end; ++i) d[i] = ee_read<uint8_t>(addr + i);
        if (end != 0) handle = bank_load(d, "EE", addr);
        else std::fprintf(stderr, "[989snd] no bank at EE 0x%08x\n", addr);
    } else if (fno == 0x59) {
        const uint32_t addr = word(send);
        const uint8_t* ram = iop_ram();
        const uint32_t end = ::rac::ps2::snd989_bank_end([&](uint32_t k) {
            uint32_t v = 0;
            if (addr < kIopRamSize && k + 4 <= kIopRamSize - addr) std::memcpy(&v, ram + addr + k, 4);
            return v;
        });
        if (end != 0 && addr < kIopRamSize && end <= kIopRamSize - addr) handle = bank_load(std::vector<u8>(ram + addr, ram + addr + end), "IOP", addr);
        else std::fprintf(stderr, "[989snd] no bank at IOP 0x%08x\n", addr);
    } else if (game().reported.insert(0x10000 | fno).second) {
        std::fprintf(stderr, "[989snd] loader function 0x%x not handled\n", fno);
    }
    ee_write<uint32_t>(recv, handle);
}

void make(Iop& io) {
    std::scoped_lock lock(io.render_lock);
    if (!io.player) {
        io.player = std::make_unique<snd::Player>();
#if defined(RAC_SOUND_PLAYER)  // (the module sound: one player for the games; rac3's own 989snd has this curve alone)
        io.player->SetGroupCurve(snd::VoiceManager::GroupCurve::SquaredGroup);
        io.player->SetFreeSilent(g_free_silent);
        if (g_voice_limit > 0) io.player->SetVoiceLimit(g_voice_limit);
#endif
    }
    if (io.streams == nullptr) io.streams = snd989_streams(io.mirror);
}
}  // namespace

// orig: (none) online: see snd989_iop.h
std::vector<uint8_t> snd989_iop_net_table() {
    Iop& io = game();
    std::vector<uint8_t> t;
    auto put = [&t](const void* p, size_t n) { t.insert(t.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
    const uint32_t n = static_cast<uint32_t>(io.bank_hash.size());
    put(&io.next_bank, 4);
    put(&n, 4);
    for (const auto& [handle, hash] : io.bank_hash) {
        put(&handle, 4);
        put(&hash, 8);
    }
    return t;
}

// orig: (none) online: see snd989_iop.h
std::string snd989_iop_net_reset(const std::vector<uint8_t>& table) {
    Iop& io = game();
    if (table.size() < 8 || !io.player) return "no sound table";
    uint32_t next = 0, n = 0;
    std::memcpy(&next, table.data(), 4);
    std::memcpy(&n, table.data() + 4, 4);
    if (table.size() != 8 + static_cast<size_t>(n) * 12) return "a sound table of the wrong size";
    // each bank of the table found among this machine's by its bytes' hash (the same bank, under this machine's handle)
    std::map<uint32_t, snd::BankHandle> banks;
    std::map<uint32_t, uint64_t> hashes;
    std::vector<std::pair<uint32_t, uint32_t>> rekey;
    std::set<uint32_t> used;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t handle;
        uint64_t hash;
        std::memcpy(&handle, table.data() + 8 + i * 12, 4);
        std::memcpy(&hash, table.data() + 12 + i * 12, 8);
        uint32_t mine = 0;
        for (const auto& [h, x] : io.bank_hash)
            if (x == hash && !used.count(h)) {
                mine = h;
                break;
            }
        if (mine == 0) {
            char why[96];
            std::snprintf(why, sizeof why, "the host's sound bank %08x is not loaded here", handle);
            return why;
        }
        used.insert(mine);
        banks[handle] = io.banks[mine];
        hashes[handle] = hash;
        rekey.emplace_back(mine, handle);
    }
    {
        std::scoped_lock lock(io.render_lock);
        for (const auto& [h, b] : io.banks)
            if (!used.count(h)) io.player->UnloadBank(b);  // (this machine's banks the host has not)
        io.banks = std::move(banks);
        io.bank_hash = std::move(hashes);
        io.next_bank = next;
        io.player->NetReset();
        if (io.streams != nullptr) snd989_stream_stop_all(io.streams);
    }
    snd::RandResetAll();
    if (g_rec.on.load(std::memory_order_relaxed)) {
        Op op = op_of(Op::NetReset);
        op.rekey = std::move(rekey);
        record(std::move(op));
    }
    return {};
}

void snd989_iop_start() {
    snd989_iop_stop();
    make(game());
    if (g_rec.on.load()) make(mirror());
}

void snd989_cmd_server(uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) { cmd_server(fno, send, ssize, recv, rsize); }
void snd989_loader_server(uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) { loader_server(fno, send, ssize, recv, rsize); }

void snd989_iop_stop() {
    for (Iop* io : {&game(), &mirror()}) {
        std::scoped_lock lock(io->render_lock);
        if (io->streams != nullptr) snd989_stream_reset(io->streams);
        io->player.reset();
        io->banks.clear();
        io->bank_hash.clear();
        io->handles.clear();
        io->next_bank = 0x00100000;
    }
}

void snd989_set_sink(Snd989Sink sink) { g_sink = sink; }
void snd989_set_external(Snd989External fn) { g_external = fn; }
void snd989_set_free_silent(bool on) { g_free_silent = on; }
void snd989_set_unheard(bool on) { g_unheard = on; }
void snd989_set_voice_limit(int n) { g_voice_limit = n; }
uint32_t snd989_bank_load(const std::vector<uint8_t>& bytes, const char* where, uint32_t at) { return bank_load(bytes, where, at); }
uint32_t snd989_bank_load_ee(uint32_t addr) {
    addr &= 0x1fffffffu;
    const uint32_t end = ::rac::ps2::snd989_bank_end([&](uint32_t k) { return ee_read<uint32_t>(addr + k); });
    if (end == 0) {
        std::fprintf(stderr, "[989snd] no bank at EE 0x%08x\n", addr);
        return 0;
    }
    std::vector<u8> d(end);
    for (uint32_t i = 0; i < end; ++i) d[i] = ee_read<uint8_t>(addr + i);
    return bank_load(std::move(d), "EE", addr);
}

void snd989_set_extras(int channels, bool hp) {
    g_extra_channels.store(channels == 6 || channels == 8 ? channels : 2, std::memory_order_relaxed);
    g_extra_hp.store(hp, std::memory_order_relaxed);
}

// orig: (none) the IOP's 1/60 s at a vsync of the game (decision 13: the game's IOP; the mirror records it)
void snd989_iop_vsync() {
    Iop& io = game();
    static int16_t pcm[kFrames * 2];
    // (M20) the sink's extras: the speakers' s16 (5.1 / 7.1), the float mix (and its speakers)
    static int16_t multi[kFrames * 8];
    static float fpcm[kFrames * 2], fmulti[kFrames * 8];
    const int ch = g_extra_channels.load(std::memory_order_relaxed);
    const bool hp = g_extra_hp.load(std::memory_order_relaxed);
    int16_t* const mp = ch > 2 ? multi : nullptr;
    float* const fp = hp ? fpcm : nullptr;
    float* const fmp = hp && ch > 2 ? fmulti : nullptr;
    ++g_vsyncs;
    // (else the mirror's output is the one played: no second mix here, when the game says so: snd989_set_unheard)
    const bool heard = !g_unheard || g_sink != nullptr || g_rec.verify || mp != nullptr || fp != nullptr;
    render(io, heard ? pcm : nullptr, kFrames, mp, ch, fp, fmp);
    if (g_vsyncs % 600 == 0) {
        static const bool count = std::getenv(RAC_ENV("SND_VOICES")) != nullptr;  // (testing) the voices alive, every 10 s
#if defined(RAC_SOUND_PLAYER)
        if (count && io.player) std::fprintf(stderr, "[989snd] v%llu: %d voices, %d sounds\n", static_cast<unsigned long long>(g_vsyncs), io.player->LiveVoices(), io.player->ActiveSounds());
#else
        if (count && io.player) std::fprintf(stderr, "[989snd] v%llu: %d sounds\n", static_cast<unsigned long long>(g_vsyncs), io.player->ActiveSounds());
#endif
    }
    {
        std::scoped_lock lock(io.render_lock);
        snd989_stream_vsync(io.streams);
    }
    float gl = 1.0f, gr = 1.0f;
    movie_gain(gl, gr);
    static int16_t movie[kFrames * 2];
    const int movie_frames = movie_hw_audio_take(movie, kFrames);
    if (heard) movie_hw_audio_add(pcm, movie, movie_frames, gl, gr);
    movie_add_extras(mp, ch, fp, fmp, movie, movie_frames, gl, gr);
    if (g_sink != nullptr) g_sink(Snd989Out{pcm, mp, ch > 2 ? ch : 2, fp, fmp}, kFrames);
    if (!g_rec.on.load(std::memory_order_relaxed)) return;
    if (vsync_left_out() && movie_frames == 0 && !g_rec.verify) {
        g_rec.left_out.fetch_add(1, std::memory_order_relaxed);
    } else {
        Op op = op_of(Op::Vsync);
        if (movie_frames > 0) op.movie.assign(movie, movie + movie_frames * 2);
        op.gl = gl;
        op.gr = gr;
        if (g_rec.verify) op.game_pcm.assign(pcm, pcm + kFrames * 2);
        record(std::move(op));
    }
}

int snd989_iop_active_sounds() {
    Iop& io = game();
    std::scoped_lock lock(io.render_lock);
    return io.player ? io.player->ActiveSounds() : 0;
}

// ---- the mirror ----

// orig: (none) decision 13
void snd989_mirror_enable() {
    make(mirror());
    g_rec.on.store(true);
}

void snd989_mirror_disable() {
    g_rec.on.store(false);
    std::scoped_lock lock(g_rec.m);
    g_rec.ops.clear();
    g_rec.vsyncs = 0;
}

bool snd989_mirror_enabled() { return g_rec.on.load(std::memory_order_relaxed); }

void snd989_mirror_set_speed(double speed) { g_rec.speed.store(speed, std::memory_order_relaxed); }
uint64_t snd989_mirror_left_out() { return g_rec.left_out.load(std::memory_order_relaxed); }

int snd989_mirror_queued() {
    std::scoped_lock lock(g_rec.m);
    return g_rec.vsyncs;
}

bool snd989_mirror_wait(double ms) {
    std::unique_lock lock(g_rec.m);
    return g_rec.cv.wait_for(lock, std::chrono::duration<double, std::milli>(ms), [] { return g_rec.vsyncs > 0; });
}

// orig: (none) decision 13: the mirror's next vsync
bool snd989_mirror_next(int16_t* out, int16_t* multi, int channels, float* hp, float* hp_multi) {
    std::deque<Op> ops;
    {
        std::scoped_lock lock(g_rec.m);
        if (g_rec.vsyncs == 0) return false;
        while (!g_rec.ops.empty()) {
            const bool v = g_rec.ops.front().kind == Op::Vsync;
            ops.push_back(std::move(g_rec.ops.front()));
            g_rec.ops.pop_front();
            if (v) break;
        }
        --g_rec.vsyncs;
    }
    for (Op& op : ops) mirror_apply(op);
    Op& v = ops.back();
    Iop& m = mirror();
    render(m, out, kFrames, multi, channels, hp, hp_multi);
    {
        std::scoped_lock lock(m.render_lock);
        snd989_stream_vsync(m.streams);
    }
    if (!v.movie.empty()) {
        movie_hw_audio_add(out, v.movie.data(), static_cast<int>(v.movie.size() / 2), v.gl, v.gr);
        movie_add_extras(multi, channels, hp, hp_multi, v.movie.data(), static_cast<int>(v.movie.size() / 2), v.gl, v.gr);
    }
    ++g_rec.rendered;
    if (!v.game_pcm.empty() && g_rec.alone == 0) {
        if (std::memcmp(v.game_pcm.data(), out, kFrames * 4) == 0) {
            ++g_rec.verify_equal;
        } else if (g_rec.verify_differ++ == 0) {
            g_rec.verify_first_differ = g_rec.rendered;
        }
    }
    return true;
}

// orig: (none) decision 13: the IOP running while the EE is busy
void snd989_mirror_alone(int16_t* out, int16_t* multi, int channels, float* hp, float* hp_multi) {
    std::deque<Op> ops;
    {
        std::scoped_lock lock(g_rec.m);
        while (!g_rec.ops.empty() && g_rec.ops.front().kind != Op::Vsync) {  // (a vsync queued meanwhile: the game is back)
            ops.push_back(std::move(g_rec.ops.front()));
            g_rec.ops.pop_front();
        }
    }
    for (Op& op : ops) mirror_apply(op);
    Iop& m = mirror();
    const bool hold = mirror_catch_up() && m.streams != nullptr;
    if (hold) {
        std::scoped_lock lock(m.render_lock);
        snd989_stream_hold(m.streams, true);
    }
    render(m, out, kFrames, multi, channels, hp, hp_multi);
    if (hold) {
        std::scoped_lock lock(m.render_lock);
        snd989_stream_hold(m.streams, false);
    }
    ++g_rec.alone;
}

std::string snd989_streams_describe(bool of_mirror) {
    Iop& io = of_mirror ? mirror() : game();
    std::scoped_lock lock(io.render_lock);
    return io.streams != nullptr ? snd989_stream_describe(io.streams) : std::string();
}

void snd989_mirror_report() {
    if (!g_rec.on.load()) return;
    std::fprintf(stderr, "[audio] the IOP's mirror: %llu vsyncs of the game played, %llu frames played alone (the game's thread stalled)",
                 static_cast<unsigned long long>(g_rec.rendered), static_cast<unsigned long long>(g_rec.alone));
    if (g_rec.verify)
        std::fprintf(stderr, "; RAC3_IOP_VERIFY: %llu vsyncs equal to the game's IOP, %llu not (the first at vsync %llu)", static_cast<unsigned long long>(g_rec.verify_equal),
                     static_cast<unsigned long long>(g_rec.verify_differ), static_cast<unsigned long long>(g_rec.verify_first_differ));
    std::fprintf(stderr, "\n");
}

}  // namespace RAC_PS2_NS
