// rac/ps2/snd989_iop.h, group iop, rac3's form (acdd3f4; docs/a5.md "Groups")
// The IOP side of 989snd, on the host: the command server (0x123456) and the bank loader (0x123457) the game's EE
// library (989snd.c, linked in the game: its client 0x13c578) calls by SIF RPC, run on OpenGOAL's 989snd
// reimplementation (third_party/989snd, as rac1-native-game adapted it, with what RAC3's driver adds).
//
// Two copies of it run (decision 13, as in rac1-native-game):
// - the game's IOP: the one the EE talks to. Its replies and its state (a sound still playing, a stream's time left)
//   are what the game reads; it advances 1/60 s at each of the game's vsyncs, on the game's thread.
// - the host's mirror: a second 989snd fed with the same commands and bank loads, in the same order, at the same
//   vsyncs, on the host's audio thread. Its output is what is heard. When the game's thread stalls (a load), the mirror
//   goes on alone, as the PS2's IOP, a processor of its own, played the music and the sounds already started while the
//   EE was busy: the game's IOP, and what the game reads, stays on the game's vsyncs. The mirror writes nothing the game
//   reads.
#pragma once

#include <rac/ps2/ns.h>
#include <cstdint>
#include <string>
#include <vector>

namespace RAC_PS2_NS {

void snd989_iop_start();  // a fresh driver (no banks, no voices, no streams)
void snd989_iop_stop();   // every sound stopped and bank unloaded
// The servers, registered with the SIF RPC layer by iop_modules_start (runtime/sif/sif_rpc.h): 0x123456 the commands,
// 0x123457 the bank loader.
void snd989_cmd_server(uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize);
void snd989_loader_server(uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize);

// A vsync of the game (iop_vsync): the game's IOP renders its 1/60 s (800 frames at 48 kHz, stereo s16), the streams'
// reader runs, the movie's samples of that 1/60 s are taken and mixed in (at the IRX's movie voices' volumes), the
// result is handed to the sink, and the vsync is recorded for the mirror.
void snd989_iop_vsync();
// The host's sink of each vsync's mix (the game's IOP's output and the movie's: 800 stereo frames), on the game's
// thread: the WAV dump (RAC3_AUDIO_WAV), the device's queue without the mirror. Null: none.
// (M20, rac1's Mix and 5.1 / 7.1) With the mix the extras asked for (snd989_set_extras): `multi` the output on 5.1 / 7.1 speakers
// (`channels` 6 / 8 per frame, the WAVE order FL FR FC LFE, then SL SR / BL BR SL SR; the voices placed by Synth::Tick), `hp` /
// `hp_multi` the high-precision mix (Synth::Tick: the voices, volumes, reverb and master volume summed in float on the s16 scale,
// without the SPU2's 16-bit clamps), stereo / `channels` per frame; each null when not asked for. Nothing the game reads changes:
// only these outputs (every voice's state, the s16 mix and the driver's replies are the same with or without them).
struct Snd989Out {
    const int16_t* pcm;
    const int16_t* multi;
    int channels;  // (multi's and hp_multi's; 2 without them)
    const float* hp;
    const float* hp_multi;
};
using Snd989Sink = void (*)(const Snd989Out& out, int frames);
void snd989_set_sink(Snd989Sink sink);
// (M20) What the game's IOP's vsync also renders for the sink: `channels` 6 / 8 the speakers' output (2: none), `hp` the float mix.
void snd989_set_extras(int channels, bool hp);

// Host knobs: the output's gain (0 mutes), the command trace (RAC3_SND_TRACE; =2: with the questions about the streams).
extern float g_snd989_gain;
extern bool g_snd989_trace;
int snd989_iop_active_sounds();
// Online play (rac3's src/net/online.cpp): what the game reads from its IOP (a play's handle, a sound still playing, a
// stream's status) depends on the IOP's whole history, which the state transfer does not carry (rac3 docs/online-mp.md 9).
// - snd989_iop_net_table: the game's IOP's banks (handle, its bytes' FNV-1a hash) and its next bank handle, from the host.
// - snd989_iop_net_reset: on every machine between the same two game frames (tick 0): the banks of the table taken under
//   its handles (found by their bytes; the others unloaded), every sound, voice and stream stopped, the handles and clocks
//   from their start, the driver's random numbers from srand(1); the mirror the same by its record. Empty when done, else
//   why not (a bank of the host's not loaded here). As rac1's.
std::vector<uint8_t> snd989_iop_net_table();
std::string snd989_iop_net_reset(const std::vector<uint8_t>& table);

// The host's mirror (see above). Enabled before the first command (snd989_iop_start), when an audio device plays it.
void snd989_mirror_enable();
void snd989_mirror_disable();  // (no device after all: nothing recorded any more, the queue dropped)
bool snd989_mirror_enabled();
// The audio thread: the vsyncs queued.
int snd989_mirror_queued();
// The audio thread: wait (at most `ms`) for a vsync to be queued; true when one is.
bool snd989_mirror_wait(double ms);
// The audio thread: the commands up to the next queued vsync applied and its 800 frames rendered into `out` (the
// movie's samples of that vsync added); false (nothing done) when no vsync is queued.
// (M20) `multi` / `hp` / `hp_multi`: also the extras (as the sink's, Snd989Out), else nullptr.
bool snd989_mirror_next(int16_t* out, int16_t* multi = nullptr, int channels = 2, float* hp = nullptr, float* hp_multi = nullptr);
// The audio thread: the game's thread is stalled. The commands it already sent applied, then 800 frames rendered by the
// mirror alone, its streams' reader run after them (the IRX's reader reads on whatever the EE does).
void snd989_mirror_alone(int16_t* out, int16_t* multi = nullptr, int channels = 2, float* hp = nullptr, float* hp_multi = nullptr);
// The game faster than the device plays (a Game Speed over x1.00; the game's thread, or the host's between two game frames): with
// `speed` over 1 as many vsyncs as leave 60 a second are not queued for the mirror. What the game sent in one goes with the next one's,
// so the music and the voices keep their pitch and tempo and each effect starts at the game's moment. A vsync with a movie's samples is
// always queued, and every one with <PREFIX>IOP_VERIFY. 1 (the default) or less: every vsync queued. The game's IOP does not change.
void snd989_mirror_set_speed(double speed);
// The vsyncs left out since the start: a host that takes a long gap between two vsyncs for a stall counts one of these as a vsync.
uint64_t snd989_mirror_left_out();
// The mirror's counters, printed at exit: vsyncs rendered, frames rendered alone, (RAC3_IOP_VERIFY) vsyncs equal / not
// equal to the game's mix before the first frame alone.
void snd989_mirror_report();
// (testing) the game's IOP's live streams, or the mirror's, as text (snd989_stream_describe)
std::string snd989_streams_describe(bool of_mirror);

// (M26) each command the game's IOP is given (the cmd server's, on the game's thread; never the host's mirror's): its id, its
// argument words (36) and its reply, after it ran; for the behaviour trace (src/host/behav_trace.h). nullptr: none.
using Snd989CommandHook = void (*)(uint32_t id, const uint32_t* args, int32_t reply);
void snd989_set_command_hook(Snd989CommandHook hook);

// (Deadlocked) A game's own IOP module that the driver calls by its id: commands 0x4c (the module, its function, 5 words) and
// 0x68 (the same, a block of 32 words in the buffer), the 36 argument words. Its reply is the command's; the mirror skips them
// (the banks the module loads, snd989_bank_load*, are recorded). Null (rac3): reported as not handled, as every other.
using Snd989External = int32_t (*)(uint32_t id, const uint32_t* args);
void snd989_set_external(Snd989External fn);
// A bank for the game's IOP (and the mirror): its bytes, or the bank at an EE address; its handle, 0 when it is not one.
uint32_t snd989_bank_load(const std::vector<uint8_t>& bytes, const char* where, uint32_t at);
uint32_t snd989_bank_load_ee(uint32_t addr);
// (Deadlocked) Before snd989_iop_start: a voice gone silent ends as in its driver (Player::SetFreeSilent; with the module sound).
void snd989_set_free_silent(bool on);
// (Deadlocked) With no sink, no verify and no extras the game's IOP advances without mixing (its answers the same). Off: rac3's.
void snd989_set_unheard(bool on);
// (RAC2) Before snd989_iop_start: at most `n` voices at once, the SPU2's 48 (Player::SetVoiceLimit; with the module sound). 0: none.
void snd989_set_voice_limit(int n);

}  // namespace RAC_PS2_NS
