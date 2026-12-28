# The players' screens shown to each other

A player can share their screen with the others of the same game. Who wants to sees it in a window over their own picture, moved,
sized and closed as they like. Nothing is shared until its player says so, and they can stop at any moment.

The code is `rac/screen` (the codec, the windows, the readers of the finished picture) and `rac/net/screen_share.h` (the messages).
What the player sees and chooses, the same in every game, is the [game chat](game-chat.md). None of it reaches a game's simulation. RAC1 is the first game with it (its `docs/multiplayer-screens.md`).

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
| 36 | say | reliable | a member to the host: I share, I stop, I watch or no longer watch these, and how good at most |
| 37 | state | reliable | the host to all with it: who shares and how good, who watches whom |
| 38 | picture | unreliable | one packet of a picture, to the host, who passes it to those who watch |
| 39 | report | unreliable | a watcher's losses, back to who shares |

Since the second version of the messages (engine after 0.1.29) both sides choose the quality. They are the first version's with
words added at the end, which that one passes over, so the two mix in one session: `adjustable()` says whether the host has the
choice, `ScreenShared::adjustable` whether who shares has. The first version gives and takes its own two layers.

**Quality.** `share_as` is the most a player gives, `watch_as` the most a player takes, for everyone or for one of them. What goes is
the lower of the two.

| Quality | Picture | Most | 60 a second |
|---|---|---|---|
| Saver | 320x180, 15 a second | 250 kbit/s | |
| Low | 480x270, 30 | 900 kbit/s | |
| Medium | 640x360, 30 | 1.5 Mbit/s | 2.25 Mbit/s |
| High | 960x540, 30 | 3 Mbit/s | 4.5 Mbit/s |
| Best | 1280x720, 30 | 6 Mbit/s | 9 Mbit/s |
| (first version's main) | 480x270, 15 | 600 kbit/s | |
| (first version's small) | 320x180, 6 | 110 kbit/s | |
| (through a relay, whatever was chosen) | 480x270, 10 | 384 kbit/s for all of them together | |

*Automatic*, for who shares, is High, less when the coder takes over 60% of a core for three seconds. For who watches it is as large as
the picture is shown (`shown(member, rows)`), less when a tenth of the packets is lost or decoding takes half the time for four
seconds; it tries again after 15 seconds, and waits twice as long each time that fails. A shape other than 16:9 has as many pixels.

One screen is coded at most twice at a time for those near (each coding costs who shares), so of three different choices the middle
one gets the lowest.

**Limits.** All screens together stay under 384 kbit/s of the relay, so a small server is never filled with video. A host sends at
most 8 Mbit/s of screens over the internet (`upload_limit`); over that, the largest are lowered first. Its own network is not counted.
One machine watches at most 3, and decodes them on a thread of its own. The rate starts low over the internet and rises until the
first loss. It falls when packets are lost (over 10%) or the ping grows; the picture then gets smaller before it gets coarse, and
the game's own messages go first. The host drops what exceeds a member's share, a picture nobody asked for, and one said to be
somebody else's.

**The privacy side.** Sharing starts with `offer(true)` and nothing else. A screen nobody watches is not even read. The state says
who is watching, for the game to show, and the game should always say on the player's own screen that it is shared. `offer(false)`
stops the reading, the coding and the sending at once.

## 4. For a game

1. Offer the capability in the Hello: `{kCapabilityScreen, 1, false}`.
2. One `ScreenFeed` for the program and one `ScreenShare` for each session; give it the session's events, then `update`.
3. When the frame is finished, before the game's own pages are drawn over it: ask `feed.size(w, h, tw, th)` what the coder wants,
   then `grab.free_slot()` and `feed.claim(now)`, and read the picture at that size with `rac/screen/grab_vk.h` or `grab_gl.h`. A
   picture of another size is scaled again on the CPU, and looks worse for it. Both copy on the GPU and hand the pixels over some frames later, so nothing waits. A renderer
   that shows its Vulkan picture through DirectX 12 or Metal reads the Vulkan one.
4. Everything the player sees and does is `rac::ui::mp::GameChat` ([game-chat.md](game-chat.md)): it calls the share, holds the
   windows (`rac::screen::Windows`) and says where each picture goes. Draw `feed.picture(member)` there.

## 5. Measured (one core of a cloud machine, game footage)

| Picture | Rate | Quality | Encode | Decode |
|---|---|---|---|---|
| 320x176, 6 a second | 90 kbit/s | 31.5 dB | 2.5 ms | 0.45 ms |
| 480x272, 15 a second | 561 kbit/s | 36.7 dB | 5 ms | 1 ms |
| 640x352, 30 a second | 1395 kbit/s | 34.7 dB | 5.6 ms | 1.1 ms |
| 960x544, 30 a second | 2920 kbit/s | 37.3 dB | 12.4 ms | 2.5 ms |
| 1280x720, 30 a second | 5892 kbit/s | 40.2 dB | 22 ms | 4.8 ms |

(The first two and the others are of different clips.) So High takes 37% of such a core from who shares and Best 66%. Best at 60 a
second is more than one: it needs a faster core, and gives fewer pictures without.

With 1% of the packets lost, 4.9% of the blocks are damaged at a given moment; with 3%, 13%.

Not measured yet: the cost on an integrated GPU, and two real machines, direct and through the relay.

## 6. Tests

- `net_screen_codec`, `net_screen_windows`, `net_screen_share` (`tests/net`): the codec against loss, cut and random packets; the
  windows; sharing between four members with loss, through a relay, against a member that cheats, with one that has not got it and
  with the first version; the qualities, a host's line and a line that gets worse. `net_screen_share` is a test for each part.
- `net_game_chat`: the game chat's places and choices, and three machines using it.
- `rac-screen-bench <raw clip>`: size, quality and time.
- `tests/screen_grab/run.sh`: the two readers and the two that put the picture in a part of the screen, on a real device (a software one will do), with Vulkan's validation.
