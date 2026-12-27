// Copyright: 2021 - 2024, Ziemas
// SPDX-License-Identifier: ISC
#pragma once
#include <list>
#include <memory>
#include <array>

#include "common/common_types.h"

#include "game/sound/common/synth.h"
#include "game/sound/common/voice.h"

namespace snd {

enum class toneflag : u16 {
  out_reverb = 1,
  out_dry = 0x10,
};

struct Tone {
  s8 Priority;
  s8 Vol;
  s8 CenterNote;
  s8 CenterFine;
  s16 Pan;
  s8 MapLow;
  s8 MapHigh;
  s8 PBLow;
  s8 PBHigh;
  u16 ADSR1;
  u16 ADSR2;
  u16 Flags;
  u8* Sample;
};

class VagVoice : public Voice {
 public:
  VagVoice(Tone& t) : tone(t) {}
  Tone& tone;
  u8 group{0};
  VolPair basevol{};
  s32 current_pm{0};
  s32 current_pb{0};
  s32 start_note{0};
  s32 start_fine{0};
  bool paused{false};
  s8 silent{4};  // (VoiceManager::FreeSilent) the ticks its envelope may still read 0
};

class VoiceManager {
 public:
  VoiceManager(Synth& synth);
  // False: the voice limit left no voice for it, the tone does not play (its voice is dead)
  bool StartTone(std::shared_ptr<VagVoice> voice);
  // rac2: at most `n` voices at once, the streams' counted (the SPU2 has 48); 0, the default: no limit. With none free a tone
  // takes the voice of the lowest priority (one releasing first, then the oldest) when that is not above its own, else it does
  // not play. A sound whose tones all fail ends, so the sounds alive stay bounded as on the console: RAC2's 52 sound slots
  // count on it
  void SetVoiceLimit(int n) { mVoiceLimit = n; }
  // Deadlocked: the driver's own end of a voice that went silent (989snd_Library 0x10a4c..0x10b64, 240 times a second): a voice
  // keyed on whose envelope reads 0 at 4 ticks running is freed. Without it a looping tone whose sustain falls to 0 never ends:
  // its sound keeps it and the voices pile up (828 after a Battledome challenge, the console has 48). Off by default
  void SetFreeSilent(bool on) { mFreeSilent = on; }
  void FreeSilent();
  void Pause(std::shared_ptr<VagVoice> voice);
  void Unpause(std::shared_ptr<VagVoice> voice);
  void SetPanTable(VolPair* table) { mPanTable = table; };

  VolPair MakeVolume(int vol1, int pan1, int vol2, int pan2, int vol3, int pan3);

  // This is super silly, but it's what 989snd does
  VolPair MakeVolumeB(int sound_vol,
                      int velocity_volume,
                      int pan,
                      int prog_vol,
                      int prog_pan,
                      int tone_vol,
                      int tone_pan);

  void SetMasterVol(u8 group, s32 volume);
  void SetPlaybackMode(s32 mode) {
    mStereoOrMono = mode;
    mSynth.SetMono(mode == 1);  // rac1: (host) the 5.1 / 7.1 placement off in mono
  }
  s16 AdjustVolToGroup(s16 involume, int group);
  // How a group's volume makes a voice's: the driver's version (RAC1's squares the product, RAC3's the group's alone)
  enum class GroupCurve : u8 { SquaredVolume, SquaredGroup };
  void SetGroupCurve(GroupCurve curve) { mGroupCurve = curve; }
  // rac3: the duckers (command 0x60) and their tick
  void SetDucker(int index, const s32* params);
  u32 DuckerTick();
  // rac3: the groups of the host's streams sounding (their voices are the IRX's voices too, owned by a stream record)
  void SetExternalSounding(u32 groups) { mExternalSounding = groups; }
  // rac3 (as rac1): the block registers (the grains' negative registers), this player's own: they were one global shared by
  // the game's 989snd and the host's mirror on the audio thread, each writing the other's; cleared by Player::NetReset
  // (rac3 docs/online-mp.md 9)
  std::array<s8, 32> mBlockReg{};

 private:
  Synth& mSynth;

  std::list<std::weak_ptr<VagVoice>> mVoices;
  void CleanVoices() {
    mVoices.remove_if([](auto& v) { return v.expired(); });
  }

  s32 mStereoOrMono{0};

  std::array<s32, 32> mMasterVol;
  std::array<s32, 32> mGroupDuck;
  struct Ducker {
    s32 source{-1};
    u32 targets{0};
    s32 level{0x10000}, attack{1}, release{1}, current{0x10000};
  };
  std::array<Ducker, 4> mDuckers{};  // rac3
  u32 mExternalSounding{0};          // rac3
  GroupCurve mGroupCurve{GroupCurve::SquaredVolume};
  int mVoiceLimit{0};                // rac2
  bool mFreeSilent{false};           // Deadlocked

  const VolPair* mPanTable{nullptr};
};

}  // namespace snd
