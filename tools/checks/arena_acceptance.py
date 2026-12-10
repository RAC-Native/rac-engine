#!/usr/bin/env python3
"""tools/checks/arena_acceptance.py - Daino's Arena as the acceptance test of the engine's mod layer on rac1 (docs/modding.md,
section 11, M1 and M2): what rac1's SDK allowed at ABI 19 still works, the same, once rac1 looks its mods up through
rac::content. Two layers, each run on its own or both:

  static   the engine's SDK profile (sdk/profiles/rac1_mod.{h,cmake}) against the game's sdk/: the baseline of every entry
           (sdk_baseline.py), the files byte-identical, and the Arena's plugin built with each, byte-identical.
  tours    the game (already built, with whatever it is being checked with: rac1 with M1's patch) run headless on the mod
           tours and the title, each compared with the golden baseline recorded on rac1's 0.x (main's behaviour):
             08_mod_night_arena, 07_mod_example_plateau   byte-identical traces, and the log's [mods] lines the baseline's
                                                           (not empty: the mod layer was used, and said the same)
             00_boot_title with RAC1_MODS=0               byte-identical trace (every mod off: vanilla)
             08_mod_night_arena again, with one more mod  the lookups used: a mod (made here, under --out) whose disc/
                                                           holds a copy of the Arena's base level's data.wad, the disc's
                                                           bytes (so nothing may change), a file of the wrong size and a
                                                           texture no texture has: byte-identical trace, and the log
                                                           says the copy was used ("disc file ... from ...") and the
                                                           wrong size refused

    python3 tools/checks/arena_acceptance.py static --game <rac1 tree> --plugin <mods/night-arena/plugin> --out <scratch>
    python3 tools/checks/arena_acceptance.py tours --game <rac1 tree, built> --assets <its assets> --mods <its mods dir>
            --baseline <golden traces dir> --out <scratch> [--lock <game.lock>] [--memory 6G]

The game, its assets and the baseline are only read: the runs write their traces and logs under --out, and the game what
it writes itself under --assets (give it a private copy where another run uses the same tree: a gate). With --lock, each
run holds that file's lock (flock), as rac1's gate runs do, one game at a time on the machine. Needs Python 3, CMake and a C
compiler (static), the game's tools/behav_trace (tours), systemd-run where --memory is given.
"""
import argparse
import filecmp
import os
import re
import shutil
import stat
import subprocess
import sys

ENGINE = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PROFILE = os.path.join(ENGINE, "sdk", "profiles")
MOD_TOURS = ("08_mod_night_arena", "07_mod_example_plateau")
VANILLA_TOUR = "00_boot_title"


def say(ok, what):
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    return 0 if ok else 1


def build_plugin(src, sdk, out):
    shutil.rmtree(out, ignore_errors=True)
    lib = os.path.join(out, "lib")
    cfg = subprocess.run(["cmake", "-S", src, "-B", os.path.join(out, "build"), "-DCMAKE_BUILD_TYPE=Release",
                          f"-DRAC1_SDK={sdk}", f"-DRAC1_PLUGIN_OUT={lib}"], capture_output=True, text=True)
    if cfg.returncode != 0:
        raise SystemExit(f"cmake (configure) failed with {sdk}:\n{cfg.stdout}{cfg.stderr}")
    b = subprocess.run(["cmake", "--build", os.path.join(out, "build")], capture_output=True, text=True)
    if b.returncode != 0:
        raise SystemExit(f"cmake (build) failed with {sdk}:\n{b.stdout}{b.stderr}")
    libs = [f for f in os.listdir(lib) if f.startswith("rac1_mod")]
    if len(libs) != 1:
        raise SystemExit(f"{lib}: expected one rac1_mod library, found {libs}")
    return os.path.join(lib, libs[0])


def static(a):
    bad = 0
    r = subprocess.run([sys.executable, os.path.join(ENGINE, "tools", "checks", "sdk_baseline.py"), ENGINE],
                       capture_output=True, text=True)
    bad += say(r.returncode == 0, "sdk_baseline.py: every entry of the baseline at its position (" +
               (r.stdout.strip().splitlines() or ["?"])[-1] + ")")
    sdk = os.path.join(a.game, "sdk")
    for f in ("rac1_mod.h", "rac1_mod.cmake"):
        bad += say(filecmp.cmp(os.path.join(sdk, f), os.path.join(PROFILE, f), shallow=False),
                   f"sdk/{f}: the engine's profile and the game's byte-identical")
    # (the same source tree for both builds: only RAC1_SDK differs, so any difference is the SDK's)
    src = os.path.join(a.out, "plugin-src")
    shutil.rmtree(src, ignore_errors=True)
    shutil.copytree(a.plugin, src)
    game_lib = build_plugin(src, sdk, os.path.join(a.out, "plugin-game"))
    engine_lib = build_plugin(src, PROFILE, os.path.join(a.out, "plugin-engine"))
    same = filecmp.cmp(game_lib, engine_lib, shallow=False)
    bad += say(same, f"the Arena's plugin built with the engine's profile and with the game's sdk/: "
                     f"{'byte-identical' if same else 'DIFFERENT'} ({os.path.getsize(engine_lib)} bytes)")
    return bad


def mods_lines(log):
    """The log's mod layer lines ([mods] ...), the paths of the builds and of the mods' folder written alike (the baseline's
    run named them relative to its worktree)."""
    out = []
    with open(log, "rb") as f:
        for raw in f.read().replace(b"\0", b"").decode("utf-8", "replace").splitlines():
            if "[mods]" in raw:
                line = raw[raw.index("[mods]"):]
                line = re.sub(r"[^\s(]*generated/mods/", "<build>/", line)  # (the builds' folder, relative or not)
                out.append(re.sub(r"[^\s(]*/mods/", "<mods>/", line))
    return out


def tours(a):
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    run_sh = os.path.join(out, "run.sh")
    scope = f"systemd-run --user --scope -q -p MemoryMax={a.memory} -p MemorySwapMax=0 " if a.memory else ""
    lock = f"flock {a.lock} " if a.lock else ""
    with open(run_sh, "w") as f:
        f.write("#!/bin/bash\n# written by arena_acceptance.py: a headless run of the game in --game (run_tours.py's --run-sh)\n"
                f"cd {a.game}\nlog=$1; shift\n"
                f"{lock}{scope}env RAC1_HEADLESS=1 RAC1_ASSETS={os.path.abspath(a.assets)} \"$@\" $ARENA_EXTRA_ENV "
                f"./build/rac1-native > $log 2>&1\necho \"exit $?\"\n")
    os.chmod(run_sh, os.stat(run_sh).st_mode | stat.S_IEXEC)
    runner = os.path.join(a.game, "tools", "behav_trace", "run_tours.py")
    bad = 0

    def run(only, sub, extra=""):
        d = os.path.join(out, sub)
        env = dict(os.environ, ARENA_EXTRA_ENV=extra)
        r = subprocess.run([sys.executable, runner, "--out-dir", d, "--compare-dir", a.baseline, "--float-eps", "0.0",
                            "--run-sh", run_sh, "--mods-dir", os.path.abspath(a.mods), "--only", only],
                           capture_output=True, text=True, env=env)
        print(r.stdout, end="", flush=True)
        return r, d

    r, d = run(",".join(MOD_TOURS), "mods")
    for t in MOD_TOURS:
        line = next((l for l in r.stdout.splitlines() if t in l), "")
        bad += say(line.startswith("[DONE]") and "DIFF" not in line and "FAIL" not in line, f"{t}: {line.strip()}")
        got, want = mods_lines(os.path.join(d, t + ".log")), mods_lines(os.path.join(a.baseline, t + ".log"))
        bad += say(bool(got) and got == want, f"{t}: its [mods] lines the baseline's ({len(got)} lines, the baseline {len(want)})")
        if got != want:
            for l in sorted(set(got) ^ set(want))[:12]:
                print(("  ours:     " if l in got else "  baseline: ") + l)
    # the lookups used: the mods' folder again, with a mod whose files are the disc's own bytes
    mods2 = os.path.join(out, "mods-lookups")
    shutil.rmtree(mods2, ignore_errors=True)
    shutil.copytree(os.path.abspath(a.mods), mods2, symlinks=True)
    extra = os.path.join(mods2, "zz-acceptance")
    os.makedirs(os.path.join(extra, "disc", "levels", "level16"))
    os.makedirs(os.path.join(extra, "textures"))
    with open(os.path.join(extra, "mod.json"), "w") as f:
        f.write('{"name": "Acceptance", "author": "arena_acceptance.py", "version": "1", '
                '"description": "the disc\'s own bytes: the mod layer used, nothing changed"}\n')
    shutil.copyfile(os.path.join(a.assets, "disc", "levels", "level16", "data.wad"),
                    os.path.join(extra, "disc", "levels", "level16", "data.wad"))
    with open(os.path.join(extra, "disc", "levels", "level16", "gameplay_pal.bin"), "wb") as f:
        f.write(b"wrong size")
    with open(os.path.join(extra, "textures", "0000000000000000.png"), "wb") as f:
        f.write(bytes.fromhex("89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c489"
                              "0000000d4944415478da63f8ffff3f0005fe02fea7d6a4860000000049454e44ae426082"))
    saved, a.mods = a.mods, mods2
    r, d = run(MOD_TOURS[0], "lookups")
    a.mods = saved
    line = next((l for l in r.stdout.splitlines() if MOD_TOURS[0] in l), "")
    bad += say(line.startswith("[DONE]") and "DIFF" not in line and "FAIL" not in line,
               f"{MOD_TOURS[0]} with the disc's own bytes as a mod's: {line.strip()}")
    got = mods_lines(os.path.join(d, MOD_TOURS[0] + ".log"))
    used = [l for l in got if "disc file levels/level16/data.wad from zz-acceptance" in l]
    listed = [l for l in got if l.startswith("[mods] zz-acceptance:")]
    bad += say(bool(used) and bool(listed), f"{MOD_TOURS[0]}: the lookup used ({(used or listed or ['no line'])[0]})")
    for l in got:
        if "zz-acceptance" in l or "conflict" in l:
            print("  " + l)

    r, d = run(VANILLA_TOUR, "vanilla", "RAC1_MODS=0")
    line = next((l for l in r.stdout.splitlines() if VANILLA_TOUR in l), "")
    bad += say(line.startswith("[DONE]") and "DIFF" not in line and "FAIL" not in line, f"{VANILLA_TOUR} (RAC1_MODS=0): {line.strip()}")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("layer", choices=("static", "tours"))
    ap.add_argument("--game", required=True)
    ap.add_argument("--plugin")
    ap.add_argument("--assets")
    ap.add_argument("--mods")
    ap.add_argument("--baseline")
    ap.add_argument("--out", required=True)
    ap.add_argument("--lock")
    ap.add_argument("--memory")
    a = ap.parse_args()
    a.game = os.path.abspath(a.game)
    if a.layer == "static":
        if not a.plugin:
            ap.error("static needs --plugin")
        bad = static(a)
    else:
        if not (a.assets and a.mods and a.baseline):
            ap.error("tours needs --assets, --mods and --baseline")
        bad = tours(a)
    print(f"arena_acceptance {a.layer}: " + ("all checks passed" if bad == 0 else f"{bad} checks failed"))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
