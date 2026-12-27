# The fake PS5: a game's console build on a Linux computer

The programs of the launcher's PS5 app, built for Linux with the console's own code (`__PROSPERO__`) and the same layer under them
(`tools/ps5/title`), and run with what a PS5 app may not do. For the faults that the PC's build cannot show. It is not an emulator:
the program is the computer's, the console's functions it calls are small stand-ins.

| File | |
| --- | --- |
| `toolchain.cmake`, `link.sh` | the build: a CMake toolchain file, `RAC_PS5_FAKE` set |
| `names.c`, `once.cpp` | names this computer's C and C++ libraries have besides the console's |
| `sce.c` | the console's functions: the pad (scripted), the sound (its time only), Vulkan's display (a window of X11), LoadExec (noted) |
| `sandbox.c` | the refusals: loaded before the C library; `/app0` is a folder, every other path is not there |
| `run.py` | a run: its own X11 display (Xvfb), the launcher's app folder seen by links, the refusals printed, pictures if asked |
| `check_saves.py` | a new game saved, ended, started again, loaded: rac1, rac2, rac3 |
| `ffmpeg.sh` | the movies' decoder, for `RAC_PS5_FFMPEG` |

Needs clang and lld 18, CMake, Ninja, glslc, Python 3, libxcb's headers, Xvfb and a Vulkan 1.3 driver (Mesa's lavapipe will do:
some 10 to 50 pictures a second at 640 x 360).

```sh
tools/ps5/fake/ffmpeg.sh ~/fake/ffmpeg
cmake -S <rac3-native> -B build-fake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=<engine>/tools/ps5/fake/toolchain.cmake \
    -DRAC_PS5_FFMPEG=~/fake/ffmpeg -DRAC3_MOVIES=OFF -DRAC3_VULKAN=REQUIRED
cmake --build build-fake --target rac3-native
tools/ps5/fake/check_saves.py rac3 build-fake/rac3-native <launcher>/dist/ps5/PPSA99402 <rac3.iso> /tmp/fake
```

rac2-native has its own layer and SDL: `tools/ps5/title/sdl/build.sh fake <vulkan headers> <folder>`, then `RAC_PS5_LAYER=<rac2-native>/tools/ps5/title`
and `RAC_PS5_LIBRARIES=<folder>/lib/libps5sdl.a` in the environment of the build, the target `rac2-app`.

## What it knows of the console

Found on a PS5 Pro, FW 14.40, in an app of ShadowMountPlus's: relative paths refused (EINVAL), `chdir` refused, the real path of a file
not told, no other programs, a write to a file as slow as 0.7 ms, `MADV_DONTNEED` keeping a page's bytes.
A thread's own variables (`thread_local`) are the compiler's emulated ones there and here (`../title/ps5_emutls.c`). Taken from a test with
anonymous memory, and only supposed for files: 400 MB of `mmap`'s memory in all.

What it does not know: the GPU and its driver, the speed, the real sound and pad, the system's own menus. A thing that passes here
is still to be seen on the console.
