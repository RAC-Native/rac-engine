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

  editor   the editor's path, end to end, on the same game: a level opened in the engine's editor model, one object moved
           2 units along x, cooked, loaded, and found moved in the game's behaviour trace, every other object in place.
           Each leg in a private copy of the assets and mods (under --out):
             the Arena                  mods/night-arena/level/level.txt through tools/editor/level_model.py (one line
                                        changed), composed by the game's own setup (--setup --level-mod), tour 08
             an original level (Veldin) level 0's gameplay file from the disc as tools/cook/rac3_gameplay.py's rac1
                                        document, through tools/editor/gameplay_model.py, cooked back (rac1_disc_file:
                                        packed, the disc file's size) into a mod's disc/, tour 01 with mods on
           Not byte for byte against the baseline (an object moved): the level's first frame against the baseline's holds
           the same objects, the moved one at its new place.

    python3 tools/checks/arena_acceptance.py static --game <rac1 tree> --plugin <mods/night-arena/plugin> --out <scratch>
    python3 tools/checks/arena_acceptance.py tours --game <rac1 tree, built> --assets <its assets> --mods <its mods dir>
            --baseline <golden traces dir> --out <scratch> [--lock <game.lock>] [--memory 6G]
    python3 tools/checks/arena_acceptance.py editor   (the arguments of tours)

The game, its assets and the baseline are only read: the runs write their traces and logs under --out, and the game what
it writes itself under --assets (give it a private copy where another run uses the same tree: a gate). With --lock, each
run holds that file's lock (flock), as rac1's gate runs do, one game at a time on the machine. Needs Python 3, CMake and a C
compiler (static), the game's tools/behav_trace (tours), systemd-run where --memory is given.
"""
import argparse
import filecmp
import json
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


def write_run_sh(a, out, assets):
    run_sh = os.path.join(out, "run.sh")
    scope = f"systemd-run --user --scope -q -p MemoryMax={a.memory} -p MemorySwapMax=0 " if a.memory else ""
    lock = f"flock {a.lock} " if a.lock else ""
    with open(run_sh, "w") as f:
        f.write("#!/bin/bash\n# written by arena_acceptance.py: a headless run of the game in --game (run_tours.py's --run-sh)\n"
                f"cd {a.game}\nlog=$1; shift\n"
                f"{lock}{scope}env RAC1_HEADLESS=1 RAC1_ASSETS={os.path.abspath(assets)} \"$@\" $ARENA_EXTRA_ENV "
                f"./build/rac1-native > $log 2>&1\necho \"exit $?\"\n")
    os.chmod(run_sh, os.stat(run_sh).st_mode | stat.S_IEXEC)
    return run_sh


def tours(a):
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    run_sh = write_run_sh(a, out, a.assets)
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


sys.path.insert(0, os.path.join(ENGINE, "tools", "cook"))
sys.path.insert(0, os.path.join(ENGINE, "tools", "editor"))


def private_assets(src, dst):
    """A copy of the game's assets the runs may write: generated/ and the files at the top copied, the rest (the disc's
    files, only read) linked."""
    shutil.rmtree(dst, ignore_errors=True)
    os.makedirs(dst)
    for e in os.listdir(src):
        s, d = os.path.join(os.path.abspath(src), e), os.path.join(dst, e)
        if e == "generated":
            shutil.copytree(s, d, symlinks=True)
        elif os.path.isfile(s) and not os.path.islink(s):
            shutil.copyfile(s, d)
        else:
            os.symlink(os.path.realpath(s), d)


def trace_frames(game, path):
    sys.path.insert(0, os.path.join(game, "tools", "behav_trace"))
    import verify_trace
    with open(path, "rb") as f:
        return list(verify_trace.iter_frames(f, path))


def objects_at(frames, level, frame=None, has=None):
    """The trace's frame (game_frame `frame`, or the first in `level` that holds the object `has`): its number, and its
    objects (class, position), sorted."""
    for fr in frames:
        objs = sorted((m.class_id, tuple(m.pos)) for m in fr.mobys)
        if fr.level_id == level and (fr.game_frame == frame if frame is not None else has in objs):
            return fr.game_frame, objs
    return None, []


def moved_check(a, tour, run_dir, level, cls, old, new):
    """The level's first frame in the run against the baseline's: the same objects, but the one at `old` now at `new`."""
    bad = 0
    o, n = (cls, tuple(old)), (cls, tuple(new))
    # (the baseline's first frame with the object; the run's frame of the same number: both runs are the same until then)
    want_f, want = objects_at(trace_frames(a.game, os.path.join(a.baseline, tour + ".r1bt")), level, has=o)
    got_f, got = objects_at(trace_frames(a.game, os.path.join(run_dir, tour + ".r1bt")), level, frame=want_f)
    bad += say(want.count(o) == 1 and n not in want, f"{tour}: the baseline has the object at {old} (frame {want_f})")
    bad += say(n in got and o not in got, f"{tour}: the run has it at {new} (frame {got_f}), none at the old place")
    rest_got, rest_want = list(got), list(want)
    if n in rest_got:
        rest_got.remove(n)
    if o in rest_want:
        rest_want.remove(o)
    bad += say(got_f == want_f and rest_got == rest_want,
               f"{tour}: every other object of that frame where it was ({len(rest_want)} objects)")
    for x in sorted(set(rest_got) ^ set(rest_want))[:8]:
        print(("  run:      " if x in rest_got else "  baseline: ") + repr(x))
    return bad


def run_tour(a, run_sh, d, tour, mods, extra=""):
    runner = os.path.join(a.game, "tools", "behav_trace", "run_tours.py")
    r = subprocess.run([sys.executable, runner, "--out-dir", d, "--run-sh", run_sh, "--mods-dir", mods, "--only", tour],
                       capture_output=True, text=True, env=dict(os.environ, ARENA_EXTRA_ENV=extra))
    print(r.stdout, end="", flush=True)
    return r


def editor(a):
    import gameplay_model
    import level_model
    import rac3_gameplay
    out = os.path.abspath(a.out)
    game = os.path.abspath(a.game)
    lock = ["flock", a.lock] if a.lock else []
    bad = 0

    # 1. the Arena: its level source, edited in the editor's model, composed by the game's own setup
    d = os.path.join(out, "editor-arena")
    os.makedirs(d, exist_ok=True)
    private_assets(a.assets, os.path.join(d, "assets"))
    mods = os.path.join(d, "mods")
    shutil.rmtree(mods, ignore_errors=True)
    shutil.copytree(os.path.abspath(a.mods), mods, symlinks=True)
    if not os.path.lexists(os.path.join(d, "data")):  # (the setup reads data/ and mods/ from its working folder)
        os.symlink(os.path.join(game, "data"), os.path.join(d, "data"))
    lt = os.path.join(mods, "night-arena", "level", "level.txt")
    with open(lt, encoding="utf-8") as f:
        before = f.read().splitlines()
    m = level_model.open_model(lt)
    ent = next(e for e in m.entities() if e.kind == "moby" and e.position() == (12.0, -24.5, 0.5))
    ent.move_by(2, 0, 0)
    m.save()
    with open(lt, encoding="utf-8") as f:
        after = f.read().splitlines()
    changed = [(x, y) for x, y in zip(before, after) if x != y]
    bad += say(len(before) == len(after) and changed == [("moby 500 12 -24.5 0.5 0", "moby 500 14 -24.5 0.5 0")],
               f"the Arena: the editor moved one object, one line of level.txt changed {changed}")
    r = subprocess.run(lock + [os.path.join(game, "build", "rac1-native"), "--setup", "--level-mod", "night-arena"],
                       cwd=d, capture_output=True, text=True, env=dict(os.environ, RAC1_ASSETS=os.path.join(d, "assets")))
    built = (r.stdout + r.stderr).strip().splitlines()
    bad += say(r.returncode == 0, f"the Arena composed by the game's setup ({(built or ['?'])[-1][:120]})")
    run_sh = write_run_sh(a, d, os.path.join(d, "assets"))
    run_tour(a, run_sh, os.path.join(d, "run"), MOD_TOURS[0], mods)
    # (level.txt's offset (176 188 104) added; the object settles on the floor, z 104, as in the baseline)
    bad += moved_check(a, MOD_TOURS[0], os.path.join(d, "run"), 16, 500, (188.0, 163.5, 104.0), (190.0, 163.5, 104.0))

    # 2. an original level: Veldin's gameplay file from the disc, as a document, edited, cooked into a mod's disc file
    d = os.path.join(out, "editor-veldin")
    os.makedirs(d, exist_ok=True)
    private_assets(a.assets, os.path.join(d, "assets"))
    mods = os.path.join(d, "mods")
    shutil.rmtree(mods, ignore_errors=True)
    os.makedirs(os.path.join(mods, "editor-veldin"))
    with open(os.path.join(mods, "editor-veldin", "mod.json"), "w") as f:
        f.write('{"name": "Editor test", "author": "arena_acceptance.py", "version": "1", '
                '"description": "Veldin with one object moved 2 units, through the engine\'s editor"}\n')
    data = rac3_gameplay.wad_decompress(rac3_gameplay.rac1_gameplay_packed(a.assets, 0))
    doc = rac3_gameplay.to_doc(data, 0, "rac1")
    bad += say(rac3_gameplay.from_doc(doc) == data, "Veldin: its gameplay file as a document and back, byte-identical")
    src = os.path.join(d, "level00.json")
    with open(src, "w") as f:
        json.dump(doc, f, indent=1)
    gm = gameplay_model.GameplayModel(src)
    old = (140.92303466796875, 136.709716796875, 42.5)  # (a class 1060 object, in every Veldin frame of the baseline's tour 01)
    ent = next(e for e in gm.entities() if e.record.get("class") == 1060 and e.position() == old)
    ent.move_by(2, 0, 0)
    new = ent.position()
    gm.save()
    edited = rac3_gameplay.from_doc(gm.doc)
    diff = sum(1 for x, y in zip(data, edited) if x != y)
    bad += say(len(edited) == len(data) and 0 < diff <= 4,
               f"Veldin: one object moved in the editor's model, {diff} bytes of the file changed")
    rel, disc = rac3_gameplay.rac1_disc_file(a.assets, gm.doc)
    path = os.path.join(mods, "editor-veldin", "disc", rel)
    os.makedirs(os.path.dirname(path))
    with open(path, "wb") as f:
        f.write(disc)
    print(f"      Veldin: cooked into the mod's disc/{rel} ({len(disc)} bytes, the disc's size)")
    run_sh = write_run_sh(a, d, os.path.join(d, "assets"))
    # (run_tours.py gives RAC1_MODS_DIR to the mod tours only)
    run_tour(a, run_sh, os.path.join(d, "run"), "01_veldin_play", mods, f"RAC1_MODS=1 RAC1_MODS_DIR={mods}")
    log = mods_lines(os.path.join(d, "run", "01_veldin_play.log"))
    used = [x for x in log if f"disc file {rel} from editor-veldin" in x]
    bad += say(bool(used), f"01_veldin_play: the log says the mod's file was used ({(used or ['no line'])[0]})")
    bad += moved_check(a, "01_veldin_play", os.path.join(d, "run"), 0, 1060, old, new)
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("layer", choices=("static", "tours", "editor"))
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
            ap.error(f"{a.layer} needs --assets, --mods and --baseline")
        bad = tours(a) if a.layer == "tours" else editor(a)
    print(f"arena_acceptance {a.layer}: " + ("all checks passed" if bad == 0 else f"{bad} checks failed"))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
