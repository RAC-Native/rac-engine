# The setup the games share

`tools/rac_setup`: what a player runs to turn their disc image into a game (`setup.sh`, `setup.cmd`), and to update it. One copy
for the games; Deadlocked and RAC3 take it. RAC1 and RAC2 still have their own (`tools/setup.py`, `setup_system.py`,
`setup_update.py`, `tools/windows/toolchain.ps1`), which this one was made from ([moving a game over](#moving-a-game-over)).
Python's standard library alone, 3.8 or newer.

## What a setup does

`setup.sh` / `setup.cmd` run the game's `tools/setup.py`:

1. **The engine and the tools.** `engine/` is brought to the release the game pins (below), before anything in it is imported. The build's
   tools are looked for; the command that installs the missing ones is said (`sudo apt install ...`: the launcher shows it). On Windows
   `setup.cmd` has already installed them, in `.toolchain/`.
2. **The disc image**, checked (its boot program) and remembered in `assets/setup-state.json`; a link to it, or its path in
   `assets/iso/disc-path.txt` where links cannot be made; the boot ELF written in `assets/dumps/`.
3. **The game's own steps**: unpacking, generating the code, building.

`[n/N] title` lines mark the steps: the launcher's progress bar reads them.

What always holds:

- The player's disc image is only read. An image of theirs that is where the link goes is kept: used when it is the same
  one, renamed beside when it is another.
- A folder that was moved or copied with its image inside uses that image, not the one at the old place.
- Sources a player changed are not overwritten without a yes.
- A console that goes away (the launcher closed, a window shut) does not stop the work.
- On Windows, a folder whose name the build's tools cannot take (`&`, `^`, `;`, ...) is refused at once, not after the downloads.

| Option | |
|---|---|
| `--iso <file>` | the disc image, the first time |
| `--update [--channel stable\|development]` | the newest release, or the newest `dev`; then the setup of it. The channel is remembered. No release yet: `dev` |
| `--check` | what a setup would redo, one line each; exit 10 when something is due, 0 when not. It changes nothing |
| `--force` | the code generated again |
| `-j N` | jobs at once; without it, by the cores and the memory |
| `--play`, `--no-play` | start the game at the end, or do not ask |

## The engine's release

`tools/engine_fetch.py` (in the game: it cannot be in the engine it fetches). In a git clone: `git submodule update`. In a folder without
git, or a clone that git cannot update: GitHub's source zip of the release `RAC_GAME_ENGINE_VERSION` names, marked in
`engine/.setup-engine-commit`; what was in `engine/` goes to `build/engine-previous`. The version is read from the engine's own
`CMakeLists.txt`: an archive that holds another one stops the setup, and `engine/` stays as it was.

## An update

`update.py`. A clone: `git fetch`, then the release's tag or `dev` fast-forwarded. A folder without git, or a clone on a computer without it:
the source zip over the folder; only files an earlier version brought are removed, and `assets/`, `build/`, `saves/` are left alone. Then the new version's
setup runs, by itself. When that fails, the sources, the engine, the program and the state are the previous ones again.

## What a game has

| File | |
|---|---|
| `tools/setup.json` | the game's names and numbers (below) |
| `tools/setup.py` | a class made from `rac_setup.setup.Setup`, with the game's `steps()`; `extra_due()` for `--check` |
| `setup.sh`, `setup.cmd`, `tools/engine_fetch.py`, `tools/windows/engine.ps1` | the same in every game: needed before `engine/` is there. Their originals are in `tools/rac_setup/game_files/`; `game_files.py check` in the game's gate, `game_files.py copy` after a change |
| `.gitattributes` | `*.cmd text eol=crlf`: cmd misreads a script without it |

`rac-engine`'s release must have `tools/rac_setup`: a game takes it with the pin that brings it.

### A game's setup.json

| Key | |
|---|---|
| `project`, `title`, `repo` | the repository's name for messages, the game's, `owner/name` on GitHub |
| `exe`, `run_args` | the program in `build/`, without `.exe`; how the setup starts it |
| `codegen_fingerprint` | the variable of `generated_sources.cmake` with the generators' fingerprint |
| `generated_cache` | the environment variable that says where the generators keep the units they made (`DL_GEN_CACHE`), for the setup to set it to `assets/generated-units`. Left out: the game's generators have no such cache |
| `build_type`, `build_inputs` | CMake's, for a new `build/`; the files and folders that make `--check` ask for a build |
| `gen_gb_per_job`, `build_gb_per_job` | the memory one job takes, for the jobs at once |
| `discs` | `{boot ELF: {serial, region, link}}`: the discs the game takes, and the link's name in `assets/iso/` |
| `needs`, `wants` | what the build needs, or does better with, for each system: keys of `system.py`'s `TABLE` |
| `windows_packages` | MSYS2 CLANG64's packages, without their prefix (`mingw-w64-clang-x86_64-`) |
| `windows_dxc` | `true`: DXC too, in `.toolchain/dxc`, for a game with the Direct3D 12 renderer ([d3d12.md](d3d12.md)) |

### Options of a game's own

`arguments()` adds them, `update_arguments()` hands them on when `--update` starts the new version's setup, and `work()` is the run itself: a game
with a run that does something else (RAC3's `--mods`, `--no-build`) answers there and leaves the rest to the shared one.

## Moving a game over

The setup of a game that has its own already, in one change:

1. its steps in the new `tools/setup.py`, its numbers in `setup.json`; the shared files copied; `tools/setup_system.py`, `setup_update.py`,
   `win_dlls.py` and `tools/windows/toolchain.ps1` out (and in `tools/removed-files.txt`, where the game has one);
2. an update **from** the last release tried, with git and with the zip: it is the old version's `update` that fetches the new files, then runs the
   new `tools/setup.py --no-play` (its options of that game's own too, `--data-iso`). The state's keys (`iso`, `boot_elf`, `update_channel`, `source_hashes`, `zip_over_git`) are the same;
3. on Windows, `.toolchain/` is kept: the marks the older scripts left (`.rac3-updated`) are taken for the new ones, and stay for a failed update that goes back to them.

## Tests

`python3 tests/setup/setup_test.py` (under a minute): a toy game installed, updated and put back, with git and without, GitHub played by
a local server. With PowerShell there, its scripts too. `python3 tests/setup/toolchain_test.py` (a minute, on Linux as root, with PowerShell and
pacman): `toolchain.ps1` stopped at every point, on a small stand-in for MSYS2. `RAC_SETUP_GITHUB_API`, `RAC_SETUP_ENGINE_ZIP` (`{}`: the version) and `RAC_SETUP_MEMORY_GB`
are for it.
