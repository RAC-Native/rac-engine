// rac/verify/trace.h - the behaviour trace's file (R1BT v1): what a game does, frame by frame, in a form that does not depend on
// where its state lives, so that a run of a later build can be compared with a golden run of an earlier one
// (tools/behav_trace/verify_trace.py reads it, and makes its small text form, the R1BD digest).
//
// From src/host/behav_trace.{h,cpp} of rac3-native-game dd030f3, where they came from rac1-native-game (native/1.0): the format is
// the same in both games, byte for byte. What a field holds in a game, and where the game keeps it, is the game's own recorder:
// it fills a TraceFrame and the mobys once a frame, and hands the sounds over as they are played.
//
// The file, little endian:
//   16 bytes   "R1BT", u32 version 1, u32 flags 0, u32 the game's word (RAC_GAME_TRACE_ID)
//   a frame    144 bytes of header (TraceFrame's fields in their order, then u32 mobys, u32 sounds, u32 0), then its mobys of 48
//              bytes (TraceMoby's fields in their order, a u16 0 after `drawn`), then its sounds of 16 bytes (TraceAudio)
#pragma once

#include <cstdint>
#include <vector>

namespace rac::verify {

inline constexpr uint32_t kTraceVersion = 1;

// one frame's header
struct TraceFrame {
    uint64_t frame = 0;  // the host's frame count
    int32_t level_id = 0;
    int32_t ovl_unit = 0;   // the overlay in memory
    int32_t game_mode = 0;
    uint32_t rng_seed = 0;  // the random numbers' state
    int32_t bolts = 0;
    int32_t hero_state = 0;
    int32_t hero_substate = 0;
    int32_t hero_health = 0;
    int32_t hero_item = 0;  // in hand
    int32_t hero_ammo = 0;  // that item's
    float hero_pos[3] = {};
    float hero_rot[3] = {};
    float hero_vel[3] = {};
    float hero_anim_pos = 0.0f;
    uint8_t hero_mode = 0;
    uint8_t hero_anim_cur = 0;
    uint8_t hero_anim_next = 0;
    uint8_t hero_anim_frame = 0;
    int32_t cam_type = -1;
    float cam_pos[3] = {};
    float cam_rot[3] = {};
    float cam_fov = 0.0f;
    int32_t ui_menu_state = -1;
    int32_t ui_menu_page = -1;
};

// one live moby
struct TraceMoby {
    int16_t class_id = 0;
    int16_t uid = -1;
    uint16_t slot_idx = 0;  // its place in the game's list
    uint16_t mode_bits = 0;
    int8_t state = 0;
    int8_t group_id = -1;
    uint8_t anim_cur = 0;
    uint8_t anim_next = 0;
    uint8_t anim_frame = 0;
    uint8_t drawn = 0;
    float pos[3] = {};
    float rot[3] = {};
    float scale = 0.0f;
    float anim_pos = 0.0f;
};

// one sound event: 1 a sound played, 2 a stream played or queued, 3 the streams stopped (4 and up: the game's own)
struct TraceAudio {
    uint16_t kind = 0;
    uint16_t flags = 0;
    uint32_t id = 0;
    int16_t vol = 0;
    int16_t pan = 0;
    int16_t pm = 0;
    int16_t pb = 0;
};

// <PREFIX>BEHAV_TRACE=<file> read; the file made and its header written: true when the trace is on (from now, or already)
bool trace_open();
// the file flushed and closed
void trace_close();
bool trace_active();
// a sound event of the frame being made (dropped when the trace is off)
void trace_audio(const TraceAudio& ev);
// one frame's record, with the sound events since the last one. `mobys` is put in the file's order first: the ones with a uid
// by uid, the others after them, then by slot and class. Flushed (unless
// RAC_KNOB_TRACE_FLUSH is 0): a run cut short still leaves whole frames.
void trace_frame(const TraceFrame& f, std::vector<TraceMoby>& mobys);

}  // namespace rac::verify
