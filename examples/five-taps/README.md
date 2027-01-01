# Five taps on Veldin

Play solo. Skip the opening scene with Start. When the prompt appears, press and release Square five times within four seconds.
A held button counts once. Win 100 bolts or see how many taps you managed.

Copy this folder to your game's `mods/five-taps`. From the game folder, run
`./build/rac1-native --setup --mod-plugin five-taps` (on Windows use `build\rac1-native.exe`).
This builds and approves native code. Only do this with code you trust.
In Options → Mods enable Five taps, confirm its code, restart and start a new game on Veldin.

Open `plugin/five_taps.c` in your copy. Try changing `SECONDS` to 2 or `GOAL` to 8.
Keep both positive. Save the file, close the game, repeat the build command and start again.
The prompt and prize follow the constants. The SDK calls `start` on entry, `step` during play
and `draw` whenever it needs a picture. To change the reward, edit `PRIZE` in the same line.
