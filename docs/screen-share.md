# The players' screens shown to each other

A player can share their screen with the others of the same game. Who wants to sees it in a window over their own picture, moved,
sized and closed as they like. Nothing is shared until its player says so, and they can stop at any moment.

The code is `rac/screen` (the codec, the windows, the readers of the finished picture) and `rac/net/screen_share.h` (the messages).
None of it reaches a game's simulation. RAC1 is the first game with it (its `docs/multiplayer-screens.md`).

## 1. The ways to do it

| | Cost for the one who shares | Cost for the one who watches | Network | Delay | Works |
|---|---|---|---|---|---|
| **A. The watcher draws the other's view** from the game's state it already has | none | a second full view of the game every frame, the heaviest thing an integrated GPU can be asked | almost nothing | none | only in Co-op: in Shared and Separate the other planet is not in memory, and another disc has other data |
| **B. Hardware video** (H.264, H.265, AV1 by the GPU's own unit) | very little | very little | 1 to 3 Mbit/s for 720p at 30 | 1 to 3 frames, plus the network | everywhere, where the driver has it |
| **C. Software video** (x264, OpenH264, libvpx, SVT-AV1) | 3 to 10 ms of a core per picture at 480x270 | 1 to 2 ms | 300 to 800 kbit/s | about the same | everywhere, with a library built for each system |
| **D. Small pictures, a small codec of our own** (chosen) | about 5 ms of one core, 15 times a second, on its own thread; the GPU only shrinks the picture and copies it | about 1 ms per picture | 100 to 600 kbit/s | one picture (66 ms), plus the network | everywhere, the same on every system and GPU |

The figures of B and C are estimates from what those encoders are known for; those of D are measured (section 5).

Why not the others, for now:

- **A** costs the most exactly where there is the least to spare, and does not work between planets or discs, which is where
  seeing the other's screen is worth the most.
- **B** is the best picture for the money, but it is five interfaces (Vulkan Video, VA-API, NVENC, AMF, Media Foundation, and
  VideoToolbox on macOS) and none is everywhere: Fedora's and openSUSE's Mesa ship without H.264 and H.265
  (<https://lwn.net/Articles/910978/>), Intel's Vulkan driver has turned its encoder off on recent GPUs
  (<https://phoronix.com/news/intel-vulkan-video-disable-new>). A fallback would be needed anyway, and that is C or D.
- **C** asks every player's setup for one more library. H.264 has patents: OpenH264 is free of fees only as the binary Cisco
  gives out (<https://en.wikipedia.org/wiki/OpenH264>). VP8, VP9 and AV1 are free, and bigger to build than the whole engine's network.

D leaves the door open: the transport and the windows do not know the codec. A better one is a new version of the capability
(section 3), used between two machines that both have it.

## 2. The codec (`rac/screen/codec.h`)

8x8 blocks of 4:2:0 colour, each unchanged, moved from the last picture, or drawn anew. The difference goes through a DCT and an
adaptive binary range coder whose first odds were learnt from game footage (`codec_odds.inc`). It is made for a network that loses
packets rather than for the best size:

- each packet (980 bytes at most) is decoded on its own: a lost one spoils only its own blocks;
- the watcher reports what it lost, and the encoder redraws those blocks and whatever was since moved from them, without a whole
  new picture. A slow refresh goes round all blocks anyway;
- the encoder is told the bits of each picture and never goes over them: a sudden change is coarse at first and clears up.

Integers only, so that every machine decodes the same picture. The decoder takes any bytes: a wrong packet is refused.

## 3. The messages (`rac/net/screen_share.h`)

Capability `engine.screen` version 1, never required. **A build without it joins and plays as before**: it is sent nothing of this,
and with a host that has not got it nobody is offered the option.

| Type | Name | Lane | |
|---|---|---|---|
| 36 | say | reliable | a member to the host: I share, I stop, I watch or no longer watch these |
| 37 | state | reliable | the host to all with it: who shares, who watches whom |
| 38 | picture | unreliable | one packet of a picture, to the host, who passes it to those who watch |
| 39 | report | unreliable | a watcher's losses, back to who shares |

Everything goes through the host, as the rest of the session does. Two layers are made, each only while somebody needs it:

| Layer | Picture | Most |
|---|---|---|
| main | 480x270, 15 a second | 600 kbit/s |
| small | 320x180, 6 a second | 110 kbit/s |

**Limits.** A connection through the relay gets the small layer, and all screens together stay under 384 kbit/s of the relay, so a
small server is never filled with video. A host sends at most 2.5 Mbit/s of screens. One machine watches at most 3, and rebuilds at most 30 pictures a second of each. The rate
falls when packets are lost (over 10%) or the ping grows, and comes back by itself; the game's own messages go first. The host
drops what exceeds a member's share, a picture nobody asked for, and one said to be somebody else's.

**The privacy side.** Sharing starts with `offer(true)` and nothing else. A screen nobody watches is not even read. The state says
who is watching, for the game to show, and the game should always say on the player's own screen that it is shared. `offer(false)`
stops the reading, the coding and the sending at once.

## 4. For a game

1. Offer the capability in the Hello: `{kCapabilityScreen, 1, false}`.
2. One `ScreenFeed` for the program and one `ScreenShare` for each session; give it the session's events, then `update`.
3. When the frame is finished, before the game's own pages are drawn over it: if `feed.due(now)`, read it with
   `rac/screen/grab_vk.h` or `grab_gl.h`. Both copy on the GPU and hand the pixels over some frames later, so nothing waits. A renderer
   that shows its Vulkan picture through DirectX 12 or Metal reads the Vulkan one.
4. `rac::screen::Windows` holds the windows: their places, the mouse on them, a pad's moves, a text to keep the layout. Draw
   `feed.picture(member)` in each.

## 5. Measured (one core of a cloud machine, game footage)

| Picture | Rate | Quality | Encode | Decode |
|---|---|---|---|---|
| 480x272, 15 a second | 561 kbit/s | 36.7 dB | 5 ms | 1 ms |
| 480x272, 15 a second | 382 kbit/s | 34.4 dB | 5 ms | 1 ms |
| 320x176, 6 a second | 90 kbit/s | 31.5 dB | 2.5 ms | 0.45 ms |

With 1% of the packets lost, 4.9% of the blocks are damaged at a given moment; with 3%, 13%.

Not measured yet: the cost on an integrated GPU, and two real machines, direct and through the relay.

## 6. Tests

- `net_screen_codec`, `net_screen_windows`, `net_screen_share` (`tests/net`): the codec against loss, cut and random packets; the
  windows; sharing between four members with loss, through a relay, against a member that cheats, and with one that has not got it.
- `rac-screen-bench <raw clip>`: size, quality and time.
- `tests/screen_grab/run.sh`: the two readers on a real device (a software one will do), with Vulkan's validation.
