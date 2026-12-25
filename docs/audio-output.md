# The sound's output (module `audio`)

What a game puts between its sound driver's mirror (`snd989_mirror_next`, `snd989_mirror_alone`) and the host's device, for the
rows every game shows under Options > Sound: **Speakers** (Stereo, 5.1, 7.1) and **Audio Mix** (Original, High Precision). The
engine's drivers already render every form; RAC1 and RAC3 play them, RAC2 and Deadlocked only the 16-bit stereo.

| Header | What it is | From |
| --- | --- | --- |
| `rac/audio/vsync_mix.h` | `VsyncMix`: one vsync (800 frames) in the form chosen, limited, ready for the device | RAC3's `iop_loop` |
| `rac/audio/device_queue.h` | `DeviceQueue`: the lock-free queue a device's callback pulls from, its latency and rate control, its fades | RAC3's `ring_push`, `pull`; Deadlocked's stereo copy |
| `rac/audio/limiter.h` | the high precision's limiter | RAC1, RAC3 |

They are headers alone: a game that does not include them does not change, and none names a device library.

## How a game takes them

- **RAC2** (its SDL stream is its queue): `mix.set(channels, hp)`, then `mix.next(snd989_mirror_next)` and
  `mix.alone(snd989_mirror_alone)` in place of the two calls, and `mix.bytes()` of `mix.device()` into a stream opened as
  `SDL_AUDIO_F32` or `SDL_AUDIO_S16` with `mix.channels()`. The counts of bytes a vsync come from `bytes()`.
- **Deadlocked**: `DeviceQueue` for its own ring and `pull`, `VsyncMix` for what it pushes (`s16()` or `f32()`, the queue's scale).
- **RAC3, RAC1**: nothing to do. RAC3 can drop its copies; RAC1's queue has more (its profiler, its log, its comparison policy).

The channels' order is the WAVE one, which SDL and miniaudio share: FL FR FC LFE SL SR, and FL FR FC LFE BL BR SL SR.
A device with fewer channels than asked for plays Stereo, as RAC3's `device_open` does: the row keeps the player's choice.
The form changes with the audio thread and the device stopped.

The options are `audio_channels` (2, 6, 8) and `audio_mix` (0, 1), RAC1's keys and values.

## Checks

`tests/audio_out`: the pointers each form asks the mirror for, what reaches the device, the limiter across vsyncs; the queue with
a steady game, a stall, a pause, a burst and two threads. Before the move, a program ran RAC3's and Deadlocked's own `ring_push` and
`pull` beside `DeviceQueue` over 240 random runs of 6000 pulls (stereo, 5.1, 7.1, s16 and f32; about 18,000 underruns and 20,000
skips): every byte and count the same.
