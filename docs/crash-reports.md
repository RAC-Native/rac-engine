# Crash reports (`rac::crash`)

When a game crashes, the player gets a message that says so and where the report is. The report is a text file they can send
us. The module is opt-in (`crash` in `RAC_GAME_MODULES` or `RAC_GAME_OPT_IN`) and installs nothing until the game calls `start()`.

It came from rac1, whose `host_window.cpp` ended a crashed game at once on Windows and wrote one line in the log.

## What the player sees

A window with the game's name as its title, in English, Italian, French, German or Spanish (the system's language):

> Ratchet & Clank: Going Commando ran into a problem and had to close.
> Your saves are as you last left them.
>
> What happened is written in this file:
> `...\crash-reports\rac2-crash-20261225-011500.txt`
>
> Nothing has been sent. If you want to help us fix it, send us the file here:
> `https://github.com/RAC-Native/rac2-native-game/issues`

It offers to open the folder. Nothing is sent, by the game or by the message.

The file is in `<data folder>/crash-reports/`, next to the saves and never among them. The newest 20 are kept. The same text goes
to the standard error output, so the launcher's log has it too.

After it, the standard error output has `[fatal] the report: <file>` and, only when the message is shown, a line that begins with
`[fatal] the message: `. The launcher looks for that one and leaves its own panel out. No such line: no window (a headless run, a
crash while closing, no report written, a Linux desktop without zenity, kdialog and xmessage), and the launcher says it.

## What the report holds

| Part | From |
|------|------|
| Why it stopped: the signal or exception, the address, or the game's own `reason()`; an uncaught C++ exception's type and text | the module |
| Game, version, engine version, compiler, date and local time, time since the start | the description and `Options` |
| System, processor, memory in use, thread | the module |
| Renderer, graphics card, driver, disc, level, state | the game: `set()`, `set_level()` |
| Registers and call stack | the module |

The call stack has each frame's file and offset (`addr2line -f -C -e <program> <offset>` with the same build) and the function's
name where the program still has its symbol table.

**Nothing personal.** The home folder is written as `~`, and the user's name is replaced wherever it appears as a word of a path.
The computer's name, the arguments, the environment and the game's memory are never written.

## How it works

1. The handler runs in a process that may be broken anywhere. It uses system calls and static storage, never the heap. The first
   crash wins: other threads that crash meanwhile wait.
   - Linux and macOS: signal handlers on their own stack, so a stack overflow is reported too.
   - Windows: the unhandled exception filter wakes a thread made beforehand, which writes the report from the crashed thread's
     context. A stack overflow leaves no room to do it in place.
2. Nothing of the game runs after the crash: no destructor, no `atexit`, no other write. A save being written then is as any
   sudden end leaves it, which is why the games write a save beside the old one and rename it.
3. The game's own program is started again with `<PREFIX>CRASH_FILE` set. `start()` sees it, puts the functions' names (and,
   on Windows, a driver the game did not name) in the report, shows the message and returns true: `main` returns before anything of the game starts. The crashed process does not
   wait for it.
4. The process ends as it would have: by the same signal (a core file where the system keeps them), or with exit code 3 on Windows.

If the report itself crashes (a broken stack), what is written stays and the message is still shown.

Under AddressSanitizer and ThreadSanitizer no handler is installed: their own reports are better. On the Wii U every call does
nothing.

## How a game takes it

```cpp
#include <rac/crash/crash.h>

int main(int argc, char** argv) {
    rac::crash::Options o;
    o.title = "Ratchet & Clank: Going Commando";
    o.version = "0.2.1";
    o.report_url = "https://github.com/RAC-Native/rac2-native-game/issues";
    o.message = !scripted_run;              // nobody there to close a window
    if (rac::crash::start(o)) return 0;     // before anything else
    ...
    rac::crash::set(rac::crash::Field::kGpu, name);
    rac::crash::set_level(level);           // each frame is fine: no lock, no allocation
    ...
    rac::crash::closing();                  // after the last frame: a crash from here is written, not shown
}
```

- `thread_start()` at the start of each thread that runs the game's code.
- `reason("no function at 0x00123456")` before the game's own `abort()`: it becomes the report's first line.
- `report(why)` for an error the game found and explains itself (the driver stopped the graphics card): it writes the same file,
  shows nothing and returns the path, for the game's own message.
- `device_lost(where)` where the renderer sees `VK_ERROR_DEVICE_LOST` and cannot start again: the game ends like a crash instead
  of staying a frozen picture, and the message says to update the driver or lower the graphics options.
- `set_vulkan_device(physical)` (`<rac/crash/vulkan.h>`, after the game's Vulkan header) names the card and its driver.
- On Direct3D 12 the game sets `Field::kGpu` alone, to `rac::vk::device_name()`: the process that shows the message finds that
  card's driver version (DXGI's, the one in the renderer's log) and puts it in the report.
- `Options::on_crash` runs once, with system calls only: rac1 hides its fullscreen window there, rac3 attaches gdb.
- A handler of the game's own for the same signal, installed after `start()`, must pass on what is not its own to the handler
  `sigaction` gave it.

## Settings

| Variable (with the game's prefix) | What it does |
|------|------|
| `CRASH_MESSAGE=0` | no window; the report only |
| `CRASH_DIR=<folder>` | the reports go there |
| `CRASH_TEST=<seconds>` | testing: a crash on purpose after that time |

`CRASH_FILE` and `CRASH_SHOWN` are the module's own, between the crashed process and the one that shows the message.

## Tests

`tests/crash`: a program that crashes on purpose in each way (bad read, write and call, stack overflow on both kinds of thread,
division, exceptions, out of memory, abort, inside a coroutine, eight threads at once, while closing, while saving, with a broken
stack), then checks the file, the message's words, how the process ended and that a save being replaced is still whole.

Wine cannot hand a stack overflow to a program, so those two cases are skipped there and need a real Windows. The macOS side has
been compiled but not run.
