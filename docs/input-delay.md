# From the pad to the screen: the queue in front of the display

With V-Sync on, a game that presents a frame a refresh is held back by nothing but the swapchain, whose queue is then always full:
a picture waits behind the ones before it. The game reads its input, then waits for room in the queue, so what it read is already
old when its frame goes out, and is shown two refreshes later or more. All of it is counted in refreshes: 4 ms each on a 240 Hz
display, 16.7 on a 60 Hz one. The same program answers much later on a 60 Hz display.

Measured in RAC2 on a Windows laptop (2026-12-26: a 60 Hz panel driven by the Intel GPU, the game on the RTX 3050 Ti, Vulkan, in a
window), medians: from the input read to its picture shown 133 ms, 83 of them after the present (five refreshes: the driver and the
compositor hold more than the swapchain's images). With the wait below 50 and 16 ms, at the same 60 pictures a second.

## The wait

`rac::platform::FrameWait` (`rac/platform/frame_wait.h`): the loop waits for the display first, and takes its events and its input
after. Three calls in the game's loop, written at the top of that header. What it asks of the window is behind four functions, so a
game with a Vulkan device of its own uses it too; for the games on `rac::vk` they are `rac::vk::FrameWaitDisplay`
(`rac/vk/frame_wait_display.h`), over `limits_queue`, `wait_frame`, `time_shown` and `take_shown_times`:

- **Vulkan**: `wait_frame(n)` waits for the n-th last present to be shown (`VK_KHR_present_id` and `VK_KHR_present_wait`). A driver
  without them, V-Sync off, and Wayland (no FIFO there: `recreate_swapchain`) have no limit and no wait: as before. A window that shows
  nothing costs one wait of 100 ms, then none until it shows something.
  Mesa on X11 says VK_ERROR_DEVICE_LOST, not VK_TIMEOUT, when the time runs out: taken as a timeout.
- **Direct3D 12**: the swapchain's waitable object, which `begin_frame` waited for already, is waited for here instead; never more than
  the two frames it allowed before. It is a semaphore, and `SetMaximumFrameLatency` adds places to it when it goes up but takes none
  when it goes down, so a lower limit holds places back (`rac/platform/queue_places.h`).
- **OpenGL**: not changed.

A game that calls none of it is as before: its presents are not even numbered.

How many frames may wait is `FrameQueue`'s (`rac/platform/frame_queue.h`): one of the game's own frames, so 1 at 60 Hz, 2 at 120, 4 at
240 (no limit, in practice). With 1, a frame's drawing and the GPU's work on it have to fit in the refresh after the wait. When they
often do not (4 late in 30 frames), one more is allowed. One more, and no further, when 4 are late in 10 s: RAC3 on Veldin with
`FRAME_QUEUE=1` answered in 33 ms and not 50, but at 59.3 pictures a second, one shown twice every second or two; it stays at 2. The lower
limit is tried again at once when the window's size changes, else after 15 s, and four times later each time it does not hold for a minute.
A try costs about 4 late frames.

| variable (with the game's prefix) | |
|---|---|
| `FRAME_QUEUE=0` | no wait, as before; `=<n>`: always n frames |
| `LATENCY=1` | every 10 s a `[latency]` line: from the input read to its picture shown, and from the picture's present to it shown. The second is the queue: one refresh or less with nothing waiting, two or more when it is full |

Not in the measure: the press waiting for the frame that reads it (half a frame on average), the pad's way to the host, and what the
display adds after the driver says that the picture is shown. On Direct3D 12 the times are of the refresh that showed the picture, from
DXGI's frame statistics (`rac/platform/present_statistics.h`); where they tell of no present, a line says what they gave.

## The games

| game | its queue | |
|---|---|---|
| RAC2 | always full with V-Sync on | has its own form of this (its `docs/pacing.md`), measured above; it can take these headers later |
| RAC3 | always full at 60 Hz (measured on the same laptop, Vulkan: 113 ms from the input to the title screen's picture, 33 with 1 frame waiting; on Veldin 99, and 50 with the 2 it went to; Direct3D 12: 33 on the title screen, on Veldin 62 to 81 as the queue fills, and 50 with 2): V-Sync alone paces it. At other refreshes its clock does, and the queue is mostly empty | on `rac::vk` |
| RAC1 | its clock paces it at 60.000 Hz: the queue fills when the display is a little slower than that (59.94, as many are), and a refresh the display or a compositor misses adds a frame to it that stays | on `rac::vk` |
| Deadlocked | the same, at 59.94 Hz: on a display made for the test, 50 ms from the input to the picture at 59.5 Hz, 17 with the wait; 26 and 17 at 60 Hz | a device of its own |

## Checked

`tests/vk` (`frame_wait`): real frames through `rac::vk` on a 60 Hz display made by the test, three images: from the input to the
picture shown 49 ms without the wait, 16.5 with it, the same after the swapchain is made again; no wait with V-Sync off; a window that
shows nothing. `tests/platform` (`frame_queue`): the limit. The Direct3D 12 part was run in RAC3 (above).
RAC2's own form of it was measured on the laptop above: from the input to the picture 99 ms before and 50 with the wait and the places
held back, 49 and 16 of them after the present.
