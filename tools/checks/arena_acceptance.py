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

  parity   the same game source built twice, with the engine it pins (--reference-game) and with this one (--game): the
           Arena's 39 test modes and the SDK probe (tools/checks/sdk_probe, the 39 services and 6 callbacks the Arena does
           not use), both plugins built with the engine's profile and given as prebuilt; each run's trace byte-identical
           and every plugin log line the same (docs/modding.md, section 13)
  wasm     the typed Arena as a WebAssembly mod (tests/build/rac1/m14-wasm.patch): the same source built natively and by
           sdk/wasm/build.sh, its 39 test modes byte-identical; then a mod broken on purpose (wasm_broken/): stopped alone
  levels   the editor's workflow on each of RAC1's 19 levels (levels()): the gameplay file through the document and the
           editor's model byte-identical, the mod's files unedited the disc's; then three still mobys moved, a tie raised
           with its collision, a shrub copied, all levels in one mod, and a run into each level (the disc's and the mod's)
           finding them in the game's memory (--only 0,7: some levels)
  editor   the editor's path, end to end, on the same game: a level opened in the engine's editor model, one object moved
           2 units along x, cooked, loaded, and found moved in the game's behaviour trace, every other object in place.
           Each leg in a private copy of the assets and mods (under --out):
             the Arena                  mods/night-arena/level/level.txt through tools/editor/level_model.py (one line
                                        changed), composed by the game's own setup (--setup --level-mod), tour 08
             an original level (Veldin) level 0's gameplay file from the disc as tools/cook/rac3_gameplay.py's rac1
                                        document, through tools/editor/gameplay_model.py, cooked back (rac1_disc_file:
                                        packed, the disc file's size) into a mod's disc/, tour 01 with mods on
             Veldin, a moby added       rac1_add_moby: a copy of a class 1060 moby 3 units away (its own uid and pvars)
             Veldin, a moby removed     rac1_remove_moby: uid 100 in no frame, the others as the baseline's; the
                                        game's moby groups and links at frame 550 name the mobys the file names
             Veldin, a tie and a shrub  raised 4 units: found at the new place in the game's memory at frame 550
                                        (RAC1_RAMDUMP), the trace byte-identical to the baseline's
             Veldin, a tie and a shrub  copies added above their originals: the game's counts and both copies in
               added                    its memory at frame 550, the trace byte-identical to the baseline's
             Veldin, collision moved    its collision block moved to the asset data's end, nothing changed: the
                                        game's mobys laid out further by the growth, the trace byte-identical
             Veldin, a pad added with   a copy of the landing pad 0.5 above it, its faces copied (the block too large
               collision                for its room: moved to the end): Ratchet 0.5 higher in every frame on it
             Veldin, collision relaid   the whole collision block laid out again, nothing moved: the trace
                                        byte-identical to the baseline's
             Veldin, the pad's collision the landing pad raised 0.5 with its collision faces (data.wad): Ratchet
                                        0.5 higher wherever the baseline has him on it
           Not byte for byte against the baseline (an object moved): the level's first frame against the baseline's holds
           the same objects, the moved one at its new place (the added one beside them). --setup-mods-dir (a game with
           tests/build/rac1/setup-mods-dir.patch): the setup also run from the game's folder with RAC1_MODS_DIR, the same
           build.

    python3 tools/checks/arena_acceptance.py static --game <rac1 tree> --plugin <mods/night-arena/plugin> --out <scratch>
    python3 tools/checks/arena_acceptance.py tours --game <rac1 tree, built> --assets <its assets> --mods <its mods dir>
            --baseline <golden traces dir> --out <scratch> [--lock <game.lock>] [--memory 6G]
    python3 tools/checks/arena_acceptance.py editor   (the arguments of tours)
    python3 tools/checks/arena_acceptance.py parity --game <rac1, this engine> --assets <its assets> --mods <its mods dir>
            --reference-game <the same rac1, its pinned engine> --reference-assets <its assets> --out <scratch>
            [--lock ...] [--memory ...] [--only arena_rail,probe_veldin]

The game, its assets and the baseline are only read: the runs write their traces and logs under --out, and the game what
it writes itself under --assets (give it a private copy where another run uses the same tree: a gate). With --lock, each
run holds that file's lock (flock), as rac1's gate runs do, one game at a time on the machine. Needs Python 3, CMake and a C
compiler (static), the game's tools/behav_trace (tours), systemd-run where --memory is given.
"""
import argparse
import atexit
import collections
import filecmp
import json
import math
import os
import re
import shutil
import signal
import stat
import struct
import subprocess
import time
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
    scope = f"systemd-run --user --scope -q -p MemoryMax={a.memory} -p MemorySwapMax=0 -p RuntimeMaxSec=1800 " if a.memory else ""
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

    # 1b. (with rac1's setup patch, tests/build/rac1/setup-mods-dir.patch) the setup composes from RAC1_MODS_DIR: from the
    # game's folder, the edited mods folder named by the variable alone
    if a.setup_mods_dir:
        gp = os.path.join(d, "assets", "generated", "mods", "night-arena", "gameplay.bin")
        with open(gp, "rb") as f:
            want = f.read()
        os.remove(gp)
        r = subprocess.run(lock + [os.path.join(game, "build", "rac1-native"), "--setup", "--level-mod", "night-arena"],
                           cwd=game, capture_output=True, text=True,
                           env=dict(os.environ, RAC1_ASSETS=os.path.join(d, "assets"), RAC1_MODS_DIR=mods))
        got = open(gp, "rb").read() if os.path.exists(gp) else b""
        bad += say(r.returncode == 0 and got == want, "the setup run from the game's folder with RAC1_MODS_DIR composes the "
                   "edited mods folder (the same gameplay.bin as from the mods' own folder)")

    # 2. an original level: Veldin's gameplay file from the disc, as a document, edited, cooked into a mod's disc file
    old = (140.92303466796875, 136.709716796875, 42.5)  # (a class 1060 object, in every Veldin frame of the baseline's tour 01)

    def move(gm, data):
        ent = next(e for e in gm.entities() if e.kind == "moby" and e.record.get("class") == 1060 and e.position() == old)
        ent.move_by(2, 0, 0)
        new = ent.position()
        edited = rac3_gameplay.from_doc(gm.doc)
        diff = sum(1 for x, y in zip(data, edited) if x != y)
        ok = say(len(edited) == len(data) and 0 < diff <= 4,
                 f"Veldin: one object moved in the editor's model, {diff} bytes of the file changed")
        return ok, lambda run_dir: moved_check(a, "01_veldin_play", run_dir, 0, 1060, old, new)

    def add(gm, data):
        like = next(e.index for e in gm.entities() if e.kind == "moby" and e.record.get("class") == 1060
                    and e.position() == old)
        new = (old[0] + 3, old[1], old[2])
        n = rac3_gameplay.rac1_add_moby(gm.doc, like, new)
        edited = rac3_gameplay.from_doc(gm.doc)
        back = rac3_gameplay.to_doc(edited, 0, "rac1")
        recs = [r for k, _, r in rac3_gameplay.instances(back) if k == "moby"]
        ok = say(len(recs) == n + 1 and recs[n]["class"] == 1060 and tuple(recs[n]["position"]) == new
                 and recs[n]["pvar_index"] != recs[like]["pvar_index"],
                 f"Veldin: a class 1060 object added beside record {like} (record {n}, uid {recs[n]['uid']}, pvars "
                 f"{recs[like]['pvar_index']} copied to {recs[n]['pvar_index']}); the file {len(data)} -> {len(edited)} bytes")
        return ok, lambda run_dir: added_check(a, "01_veldin_play", run_dir, 0, 1060, old, new)

    def remove(gm, data):
        gone = next(e.index for e in gm.entities() if e.kind == "moby" and e.record.get("class") == 1060
                    and e.position() == old)
        vanilla = rac3_gameplay.to_doc(data, 0, "rac1")
        r = rac3_gameplay.rac1_remove_moby(gm.doc, gone)
        edited = rac3_gameplay.from_doc(gm.doc)
        recs = [x for k, _, x in rac3_gameplay.instances(rac3_gameplay.to_doc(edited, 0, "rac1")) if k == "moby"]
        ok = say(len(recs) == 295 and r["uid"] not in [x["uid"] for x in recs],
                 f"Veldin: record {gone} (class 1060, uid {r['uid']}, in a moby group) removed, the {len(recs) - gone} after it "
                 f"one place down and the links and groups naming them renamed; the file {len(data)} -> {len(edited)} bytes")
        return ok, lambda run_dir: removed_check(a, run_dir, r["uid"], vanilla)

    # a tie and a shrub in the camera's view at frame 550 of tour 01 (a platform beyond Ratchet, a plant beside it)
    tie_at, shrub_at = (150.8, 127.1, 29.4), (150.8, 121.2, 29.5)

    def near(e, kind, cls, p):
        q = e.position()
        return e.kind == kind and e.record.get("class") == cls and q and max(abs(q[i] - p[i]) for i in range(3)) < 0.05

    def ties(gm, data):
        moved = []
        for kind, cls, p in (("tie", 2260, tie_at), ("shrub", 467, shrub_at)):
            ent = next(e for e in gm.entities() if near(e, kind, cls, p))
            before = ent.position()
            ent.move_by(0, 0, 4)
            moved.append((kind, before, ent.position()))
        edited = rac3_gameplay.from_doc(gm.doc)
        diff = sum(1 for x, y in zip(data, edited) if x != y)
        ok = say(len(edited) == len(data) and 0 < diff <= 8,
                 f"Veldin: a tie and a shrub raised 4 units in the editor's model, {diff} bytes of the file changed")
        return ok, lambda run_dir: ties_check(a, run_dir, moved)

    def add_static(gm, data):
        added = []
        for kind, cls, p, dz in (("tie", 2260, tie_at, 4.0), ("shrub", 467, shrub_at, 3.0)):
            like = next(e for e in gm.entities() if near(e, kind, cls, p))
            q = like.position()
            n = rac3_gameplay.rac1_add_static(gm.doc, kind, like.index, (q[0], q[1], q[2] + dz))
            added.append((kind, tuple(q), (q[0], q[1], q[2] + dz), n))
        edited = rac3_gameplay.from_doc(gm.doc)
        back = rac3_gameplay.to_doc(edited, 0, "rac1")
        counts = {k: sum(1 for kk, _, _ in rac3_gameplay.instances(back) if kk == k) for k in ("tie", "shrub")}
        ok = say(counts == {"tie": 1115, "shrub": 1698},
                 f"Veldin: a copy of the platform (tie class 2260, record {added[0][3]}) 4 units above it and of the plant "
                 f"(shrub class 467, record {added[1][3]}) 3 units above it, each after its class's last; "
                 f"{counts['tie']} ties, {counts['shrub']} shrubs; the file {len(data)} -> {len(edited)} bytes")
        return ok, lambda run_dir: static_added_check(a, run_dir, added, counts)

    # the tie Ratchet stands on at the start of tour 01 (class 2260, the landing pad's), raised 0.5 with its collision
    pad_at = (130.8, 117.4, 31.2)

    def tie_collision(gm, data, dz=0.5):
        import rac1_collision
        ent = next(e for e in gm.entities() if near(e, "tie", 2260, pad_at) or
                   (e.kind == "tie" and e.record.get("class") == 2260 and e.position() and
                    max(abs(e.position()[i] - pad_at[i]) for i in range(3)) < 0.1))
        before = (list(ent.record["matrix"]), list(ent.position()))
        ent.move_by(0, 0, dz)
        after = (list(ent.record["matrix"]), list(ent.position()))
        raw = open(os.path.join(a.assets, "disc", "levels", "level00", "data.wad"), "rb").read()
        moved = []

        def edit(coll, dw):
            moved.extend(rac1_collision.move_tie_collision(coll, dw.tie_class_points()[2260], before, after))
        out, _ = rac1_collision.edit_data_wad(raw, edit, level=0)
        back = rac1_collision.DataWad(out)
        start, size = back.collision_span()
        where = ("laid out again in its room" if start == rac1_collision.DataWad(raw).collision_span()[0] else
                 f"too large for its room: moved to the asset data's end ({start:#x}, {size} bytes; the asset data "
                 f"{len(back.data) - len(rac1_collision.DataWad(raw).data)} bytes larger)")
        coll = rac1_collision.Collision(back.data[start:start + size])
        on = rac1_collision.tie_faces_on(back.tie_class_points()[2260], *after)
        raised = [f for f, _ in coll.faces() if all(on(p) for p in f)]
        ok = say(len(out) == len(raw) and len(moved) > 0 and len(raised) >= len(moved),
                 f"Veldin: the landing pad's tie {'raised' if dz > 0 else 'lowered'} {abs(dz)} in the editor's model and its {len(moved)} collision faces with it "
                 f"(data.wad: the collision block {where}, the asset data packed again, {len(out)} bytes, "
                 f"the disc's size; {len(raised)} faces where the tie now is)")
        return ok, lambda run_dir: pad_check(a, run_dir, before[1], dz), {"levels/level00/data.wad": out}

    def tie_added_collision(gm, data):
        import rac1_collision
        like = next(e for e in gm.entities() if e.kind == "tie" and e.record.get("class") == 2260 and e.position() and
                    max(abs(e.position()[i] - pad_at[i]) for i in range(3)) < 0.1)
        q = list(like.position())
        orig = (list(like.record["matrix"]), q)
        n = rac3_gameplay.rac1_add_static(gm.doc, "tie", like.index, (q[0], q[1], q[2] + 0.5))
        at = (list(orig[0]), [q[0], q[1], q[2] + 0.5])
        raw = open(os.path.join(a.assets, "disc", "levels", "level00", "data.wad"), "rb").read()
        copied = []

        def edit(coll, dw):
            copied.extend(rac1_collision.copy_tie_collision(coll, dw.tie_class_points()[2260], orig, at))
        out, _ = rac1_collision.edit_data_wad(raw, edit, level=0)
        back = rac1_collision.DataWad(out)
        start, size = back.collision_span()
        coll = rac1_collision.Collision(back.data[start:start + size])
        on_new = rac1_collision.tie_faces_on(back.tie_class_points()[2260], *at)
        on_old = rac1_collision.tie_faces_on(back.tie_class_points()[2260], *orig)
        new = [f for f, _ in coll.faces() if all(on_new(p) for p in f)]
        old = [f for f, _ in coll.faces() if all(on_old(p) for p in f)]
        ok = say(len(copied) > 0 and len(new) >= len(copied) and len(old) >= len(copied),
                 f"Veldin: a copy of the landing pad (tie record {n}) 0.5 above it, its {len(copied)} collision faces "
                 f"copied with it ({len(new)} faces where the copy is, {len(old)} where the original is; the block at the "
                 f"asset data's end, {size} bytes)")
        return ok, lambda run_dir: pad_check(a, run_dir, q, 0.5), {"levels/level00/data.wad": out}

    def collision_moved(gm, data):
        import rac1_collision
        raw = open(os.path.join(a.assets, "disc", "levels", "level00", "data.wad"), "rb").read()
        out, _ = rac1_collision.edit_data_wad(raw, lambda coll, dw: None, level=0, relocate=True)
        dw, back = rac1_collision.DataWad(raw), rac1_collision.DataWad(out)
        (s0, n0), (s1, n1) = dw.collision_span(), back.collision_span()
        same = sorted(rac1_collision.Collision(dw.data[s0:s0 + n0]).faces()) == \
            sorted(rac1_collision.Collision(back.data[s1:s1 + n1]).faces())
        grow = len(back.data) - len(dw.data)
        ok = say(same and s1 > s0 and s1 + n1 == len(back.data),
                 f"Veldin: its collision block moved, nothing changed, from {s0:#x} to the asset data's end ({s1:#x}): the "
                 f"asset data {grow} bytes larger (its room {rac1_collision.growth_room(0)})")
        return ok, lambda run_dir: collision_moved_check(a, run_dir, grow), {"levels/level00/data.wad": out}

    def relaid(gm, data):
        import rac1_collision
        raw = open(os.path.join(a.assets, "disc", "levels", "level00", "data.wad"), "rb").read()

        def edit(coll, dw):
            coll.edited = True  # (nothing moved: the whole block laid out again, as an edit lays it out)
        out, _ = rac1_collision.edit_data_wad(raw, edit)
        dw, back = rac1_collision.DataWad(raw), rac1_collision.DataWad(out)
        start, size = dw.collision_span()
        before = rac1_collision.Collision(dw.data[start:start + size])
        after = rac1_collision.Collision(back.data[start:start + size])
        rest = dw.data[:start] + dw.data[start + size:] == back.data[:start] + back.data[start + size:]
        ok = say(len(out) == len(raw) and rest and sorted(before.faces()) == sorted(after.faces()) and
                 back.data[start:start + size] != dw.data[start:start + size],
                 f"Veldin: its collision block laid out again with nothing moved (the same {len(before.faces())} faces, "
                 f"other bytes of the asset data unchanged), data.wad written as an edit writes it")
        return ok, lambda run_dir: relaid_check(a, run_dir), {"levels/level00/data.wad": out}

    if not a.only:
        bad += pal_files(a)

    for name, what, edit, extra in (("editor-veldin", "one object moved 2 units", move, ""),
                                    ("editor-veldin-add", "one object added", add, ""),
                                    ("editor-veldin-remove", "one object removed", remove, "RAMDUMP"),
                                    ("editor-veldin-ties", "a tie and a shrub raised", ties, "RAMDUMP"),
                                    ("editor-veldin-add-static", "a tie and a shrub added", add_static, "RAMDUMP"),
                                    ("editor-veldin-collision-relaid", "its collision laid out again", relaid, ""),
                                    ("editor-veldin-collision-moved", "its collision moved to the end", collision_moved, ""),
                                    ("editor-veldin-tie-added-collision", "a pad added 0.5 above with collision",
                                     tie_added_collision, ""),
                                    ("editor-veldin-tie-collision", "the landing pad raised with its collision",
                                     tie_collision, "")):
        if a.only and name not in a.only.split(","):
            continue
        bad += veldin_leg(a, out, name, what, edit, extra)
    return bad


def pal_files(a):
    """The PAL gameplay files (rac1_pal_doc): each level's unedited document gives its disc's gameplay_pal.bin
    byte-identical; with a moby added (a copy of one whose pvars differ between the two files) and the first removed, the
    PAL file has the PAL bytes everywhere but the edit's own (the removal's renamed link words, the copy's -1 links), the
    copy the PAL bytes of its original."""
    import rac3_gameplay as g
    bad = 0
    for level in range(19):
        packed = g.rac1_gameplay_packed(a.assets, level)
        with open(os.path.join(a.assets, "disc", "levels", "level%02d" % level, "gameplay_pal.bin"), "rb") as f:
            pal = g.wad_decompress(f.read())
        d = g.to_doc(g.wad_decompress(packed), level, "rac1")
        n0, p0 = g._raw(g._region(d, 22)), g._raw(g._region(g.to_doc(pal, level, "rac1"), 22))
        same = g.from_doc(g.rac1_pal_doc(a.assets, d)) == pal
        t0 = g._raw(g._region(d, 21))
        recs = next(r for r in d["regions"] if r.get("instances") == "moby")["records"]
        ent = lambda t, i: struct.unpack_from("<2i", t, 8 * i)
        like = next(i for i, r in enumerate(recs) if r["pvar_index"] >= 0 and i > 0 and
                    (lambda o, n: n0[o:o + n] != p0[o:o + n])(*ent(t0, r["pvar_index"])))
        o0, s0 = ent(t0, recs[like]["pvar_index"])
        k = g.rac1_add_moby(d, like, [1.0, 2.0, 3.0])
        ni = recs[k]["pvar_index"]
        g.rac1_remove_moby(d, 0)
        e, ep = g._raw(g._region(d, 22)), g._raw(g._region(g.rac1_pal_doc(a.assets, d), 22))
        edited = [i for i in range(len(n0)) if e[i] != n0[i]]
        rest = all(ep[i] == (e[i] if e[i] != n0[i] else p0[i]) for i in range(len(n0)))
        off, size = ent(g._raw(g._region(d, 21)), ni)
        copy = all(ep[off + i] == (e[off + i] if e[off + i] != n0[o0 + i] else p0[o0 + i]) for i in range(s0))
        diff = sum(1 for i in range(s0) if p0[o0 + i] != n0[o0 + i])
        bad += say(same and rest and copy and size == s0,
                   f"level {level:2d}: its PAL file from its document byte-identical; edited (moby {like} copied, its "
                   f"pvars {diff} bytes apart in the two files; moby 0 removed, {len(edited)} pvar bytes renamed), "
                   f"the PAL bytes but the edit's")
    return bad


def removed_check(a, run_dir, uid, vanilla):
    """The removed moby in no frame, every other one where the baseline has it in every frame; in the game's memory at
    frame 550 (RAC1_RAMDUMP; NTSC-U Veldin: the overlay's addresses as they are) the moby groups (0x1ab840, their
    count 0x15fff4) and the moby links (the pvar words of block 20) name, through the spawned mobys (0x15ffd8, 0x100
    each, the uid at +0xb2, the pvars at +0x78), the mobys the disc's file names (by their uids), the removed one left out."""
    import rac3_gameplay
    bad = 0
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace
    with open(os.path.join(a.baseline, "01_veldin_play.r1bt"), "rb") as fa, \
            open(os.path.join(run_dir, "01_veldin_play.r1bt"), "rb") as fb:
        base = list(verify_trace.iter_frames(fa, "baseline"))
        run = list(verify_trace.iter_frames(fb, "run"))
    seen = sum(1 for f in run if any(m.uid == uid for m in f.mobys))
    other = sum(1 for x, y in zip(base, run)
                if sorted((m.uid, m.class_id, tuple(m.pos)) for m in x.mobys if m.uid != uid) !=
                sorted((m.uid, m.class_id, tuple(m.pos)) for m in y.mobys))
    bad += say(len(base) == len(run) and seen == 0 and other == 0,
               f"01_veldin_play: uid {uid} in no frame (of {len(run)}), every other object where the baseline has it in "
               f"every frame ({other} frames differ)")
    with open(os.path.join(run_dir, "ram550.bin"), "rb") as f:
        ram = f.read(32 << 20)
    w = lambda at: struct.unpack_from("<I", ram, at)[0]
    first, end = w(0x15ffd8), w(0x15ffdc)
    uid_of = lambda k: struct.unpack_from("<H", ram, first + k * 0x100 + 0xb2)[0] if 0 <= k < (end - first) // 0x100 else None
    spawned = {uid_of(k): first + k * 0x100 for k in range((end - first) // 0x100)}
    recs = [x for k, _, x in rac3_gameplay.instances(vanilla) if k == "moby"]
    # the groups: the disc's lists (places -> uids), the mobys that spawned, the removed one left out
    gb = rac3_gameplay._raw(rac3_gameplay._region(vanilla, 18))
    n = struct.unpack_from("<i", gb, 0)[0]
    want, got = [], []
    for g in range(n):
        off = struct.unpack_from("<i", gb, 0x10 + 4 * g)[0]
        ids, k = [], 0x10 + 4 * n + off
        while off >= 0:
            v = struct.unpack_from("<H", gb, k)[0]
            ids.append(recs[v & 0x7fff]["uid"])
            k += 2
            if v & 0x8000:
                break
        want.append([u for u in ids if u in spawned and u != uid])
    for g in range(w(0x15fff4)):
        p, lst = w(0x1ab840 + 4 * g), []
        while p and len(lst) < 0x800:
            v = struct.unpack_from("<h", ram, p)[0]
            lst.append(uid_of(v & 0x7fff))
            p += 2
            if v & 0x8000:
                break
        got.append(lst)
    want = want[:len(got)]
    want = [x if x else [] for x in want]
    got = [x if x else [] for x in got]
    bad += say(want == got, f"01_veldin_play: the game's {len(got)} moby groups at frame 550 name the mobys the disc's file "
                            f"names ({sum(len(x) for x in got)} entries), the removed one left out")
    # the links: each word names, by uid, the moby the disc's file names
    table, data = rac3_gameplay._raw(rac3_gameplay._region(vanilla, 21)), rac3_gameplay._raw(rac3_gameplay._region(vanilla, 22))
    links = ok = 0
    for i, o in rac3_gameplay._fixup_rows(rac3_gameplay._raw(rac3_gameplay._region(vanilla, 20)))[0]:
        target = struct.unpack_from("<i", data, struct.unpack_from("<i", table, 8 * i)[0] + o)[0]
        for owner in (x["uid"] for x in recs if x["pvar_index"] == i):
            if owner not in spawned or target < 0:
                continue
            links += 1
            v = struct.unpack_from("<i", ram, w(spawned[owner] + 0x78) + o)[0]
            expect = recs[target]["uid"]
            ok += (uid_of(v) if v >= 0 else None) == (expect if expect != uid and expect in spawned else None)
    bad += say(links > 0 and ok == links, f"01_veldin_play: the game's moby links at frame 550 name the mobys the disc's "
                                          f"file names ({ok} of {links})")
    return bad


def static_added_check(a, run_dir, added, counts):
    """The game's memory at frame 550: the tie and shrub counts (0x160fcc, 0x160490) the file's, each copy's position
    and its original's both there; the trace byte-identical to the baseline's (drawn only: no collision of their own)."""
    bad = 0
    with open(os.path.join(run_dir, "ram550.bin"), "rb") as f:
        ram = f.read(32 << 20)
    w = lambda at: struct.unpack_from("<I", ram, at)[0]
    bad += say((w(0x160fcc), w(0x160490)) == (counts["tie"], counts["shrub"]),
               f"01_veldin_play: the game's {w(0x160fcc)} ties and {w(0x160490)} shrubs at frame 550")
    for kind, old, new, _ in added:
        o, n = ram.find(struct.pack("<3f", *old)), ram.find(struct.pack("<3f", *new))
        bad += say(o >= 0 and n >= 0, f"01_veldin_play: the {kind}'s copy in the game's memory at frame 550 ({new[2]:.2f} high, "
                                      f"at {n:#x}), its original still at {old[2]:.2f}")
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace
    same, msg = verify_trace.compare_files(os.path.join(a.baseline, "01_veldin_play.r1bt"),
                                           os.path.join(run_dir, "01_veldin_play.r1bt"), 0.0, 5)
    bad += say(same, "01_veldin_play: the trace byte-identical to the baseline's (" + msg.strip().splitlines()[-1][:100] + ")")
    return bad


def relaid_check(a, run_dir):
    """Tour 01 on the relaid collision byte-identical to the baseline's: the layout an edit writes is the game's."""
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace
    same, msg = verify_trace.compare_files(os.path.join(a.baseline, "01_veldin_play.r1bt"),
                                           os.path.join(run_dir, "01_veldin_play.r1bt"), 0.0, 5)
    return say(same, "01_veldin_play on the relaid collision: the trace byte-identical to the baseline's ("
               + msg.strip().splitlines()[-1][:100] + ")")


def collision_moved_check(a, run_dir, grow):
    """The game laid out after the larger asset data (its log's moby range further by the growth, 64-aligned), the
    trace byte-identical to the baseline's: the game finds the collision by the index alone."""
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace

    def mobys(path):
        for line in open(path, "rb").read().decode("utf-8", "replace").splitlines():
            m = re.search(r"level 0 started: mode \d+, mobys ([0-9a-f]+)\.\.([0-9a-f]+)", line)
            if m:
                return int(m.group(1), 16), int(m.group(2), 16)
    b, r = mobys(os.path.join(a.baseline, "01_veldin_play.log")), mobys(os.path.join(run_dir, "01_veldin_play.log"))
    bad = say(b and r and r[0] - b[0] == r[1] - b[1] and 0 < r[0] - b[0] and abs((r[0] - b[0]) - grow) < 64,
              f"01_veldin_play: the game's mobys {b[0]:#x}..{b[1]:#x} -> {r[0]:#x}..{r[1]:#x} ({r[0] - b[0]} bytes further, "
              f"the asset data {grow} larger)" if b and r else "01_veldin_play: no moby range in the log")
    same, msg = verify_trace.compare_files(os.path.join(a.baseline, "01_veldin_play.r1bt"),
                                           os.path.join(run_dir, "01_veldin_play.r1bt"), 0.0, 5)
    return bad + say(same, "01_veldin_play on the moved collision: the trace byte-identical to the baseline's ("
                     + msg.strip().splitlines()[-1][:100] + ")")


def pad_check(a, run_dir, pad, dz=0.5):
    """Ratchet where the baseline has him, `dz` higher in every frame where he stands on the pad (within 3 units of it)."""
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace
    with open(os.path.join(a.baseline, "01_veldin_play.r1bt"), "rb") as fa, \
            open(os.path.join(run_dir, "01_veldin_play.r1bt"), "rb") as fb:
        base = list(verify_trace.iter_frames(fa, "baseline"))
        run = list(verify_trace.iter_frames(fb, "run"))
    on_pad = [(x, y) for x, y in zip(base, run) if math.dist(x.hero_pos[:2], pad[:2]) < 3.0]
    higher = [1 for x, y in on_pad if abs(y.hero_pos[2] - x.hero_pos[2] - dz) < 0.02 and
              max(abs(y.hero_pos[i] - x.hero_pos[i]) for i in range(2)) < 0.02]
    return say(len(base) == len(run) and on_pad and len(higher) == len(on_pad),
               f"01_veldin_play: Ratchet stands {abs(dz)} {'higher' if dz > 0 else 'lower'} on the {'raised' if dz > 0 else 'lowered'} pad in {len(higher)} of the {len(on_pad)} frames "
               f"the baseline has him on it (z {on_pad[0][0].hero_pos[2]:.3f} -> {on_pad[0][1].hero_pos[2]:.3f})" if on_pad else
               "01_veldin_play: Ratchet on the pad in no frame")


def ties_check(a, run_dir, moved):
    """The game's memory at frame 550 (RAC1_RAMDUMP): each moved tie's and shrub's position at its new place, none at its
    old (the load copies the records' matrices into the instances the renderer reads); the trace byte-identical to the
    baseline's (ties and shrubs change no behaviour: their collision is the level's, in data.wad)."""
    bad = 0
    with open(os.path.join(run_dir, "ram550.bin"), "rb") as f:
        ram = f.read(32 << 20)
    for kind, before, after in moved:
        old_at, new_at = ram.find(struct.pack("<3f", *before)), ram.find(struct.pack("<3f", *after))
        bad += say(new_at >= 0 and old_at < 0, f"01_veldin_play: the {kind}'s position in the game's memory at frame 550 is "
                   f"the new one ({after[2]:.2f} high, at {new_at:#x}), the old one nowhere")
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace
    same, msg = verify_trace.compare_files(os.path.join(a.baseline, "01_veldin_play.r1bt"),
                                           os.path.join(run_dir, "01_veldin_play.r1bt"), 0.0, 5)
    bad += say(same, "01_veldin_play: the trace byte-identical to the baseline's (" + msg.strip().splitlines()[-1][:100] + ")")
    return bad


def added_check(a, tour, run_dir, level, cls, like, new):
    """The baseline's first frame with the object `like`, in the run: the same objects and one more of its class at `new`."""
    bad = 0
    o, n = (cls, tuple(like)), (cls, tuple(new))
    want_f, want = objects_at(trace_frames(a.game, os.path.join(a.baseline, tour + ".r1bt")), level, has=o)
    got_f, got = objects_at(trace_frames(a.game, os.path.join(run_dir, tour + ".r1bt")), level, frame=want_f)
    bad += say(n in got and n not in want and o in got, f"{tour}: the added object at {new} (frame {got_f}), the one it "
                                                         f"copies still at {like}")
    rest = list(got)
    if n in rest:
        rest.remove(n)
    bad += say(rest == want, f"{tour}: every other object of that frame where the baseline has it ({len(want)} objects)")
    for x in sorted(set(rest) ^ set(want))[:8]:
        print(("  run:      " if x in rest else "  baseline: ") + repr(x))
    return bad


LEVEL_NAMES = ("Veldin", "Novalis", "Aridia", "Kerwan", "Eudora", "Rilgar", "Blarg", "Umbris", "Batalia", "Gaspar",
               "Orxon", "Pokitaru", "Hoven", "Gemlik", "Oltanis", "Quartu", "Kalebo III", "Drek's fleet", "Veldin finale")


def run_level(a, assets, level, d, env=""):
    """The game run headless into level `level` (RAC1_GOTO at frame 80, 1100 frames, its memory dumped at frame 1090):
    (log text, memory)."""
    os.makedirs(d, exist_ok=True)
    log, ram = os.path.join(d, "game.log"), os.path.join(d, "ram.bin")
    scope = f"systemd-run --user --scope -q -p MemoryMax={a.memory} -p MemorySwapMax=0 -p RuntimeMaxSec=1800 " if a.memory else ""
    lock = f"flock {a.lock} " if a.lock else ""
    subprocess.run(f"cd {a.game} && {lock}{scope}env RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_ASSETS={assets} "
                   f"RAC1_GOTO={level}@80 RAC1_FRAMES=1100 RAC1_RAMHASH={d}/ramhash RAC1_RAMDUMP=1090,{ram} {env} "
                   f"nice ./build/rac1-native > {log} 2>&1", shell=True)
    text = open(log, "rb").read().decode("utf-8", "replace")
    mem = open(ram, "rb").read(32 << 20) if os.path.exists(ram) else b""
    return text, mem


def spawned_mobys(text, mem, level):
    """The spawned mobys in a run's memory: {uid: address}, from the game's log line `level N started: ... mobys X..Y`
    (0x100 bytes each, the uid at +0xb2; the overlay's fixed addresses move with each level's image)."""
    m = re.search(rf"level {level} started: mode \d+, mobys ([0-9a-f]+)\.\.([0-9a-f]+)", text)
    if not m or not mem:
        return {}
    a0, a1 = int(m.group(1), 16), int(m.group(2), 16)
    return {struct.unpack_from("<H", mem, p + 0xb2)[0]: p for p in range(a0, a1, 0x100)}


def levels(a):
    """The editor's workflow on each of the game's 19 levels: its gameplay file as a document, through the editor's model
    and back; unedited, the mod's files (rac1_mod_files) the disc's (no data.wad); edited (a still moby moved 1 along x,
    a tie with collision raised 0.25 with its faces, a copy of a shrub 1 above it), cooked into one mod and seen in the
    game's memory in that level (a run per level, the disc's and the mod's)."""
    import gameplay_model
    import rac1_collision
    import rac3_gameplay as g
    out = os.path.abspath(a.out)
    assets = os.path.join(out, "levels-assets")
    private_assets(a.assets, assets)
    mods = os.path.join(out, "levels-mods")
    shutil.rmtree(mods, ignore_errors=True)
    os.makedirs(os.path.join(mods, "levels-edit"))
    with open(os.path.join(mods, "levels-edit", "mod.json"), "w") as f:
        f.write('{"name": "Editor test, all levels", "author": "arena_acceptance.py", "version": "1", '
                '"description": "Each level edited through the engine\'s editor"}\n')
    want, disc_mem = {}, {}
    bad = 0
    picked = [int(x) for x in a.only.split(",")] if a.only else range(19)
    for level in picked:
        name = f"{LEVEL_NAMES[level]} ({level})"
        packed = g.rac1_gameplay_packed(a.assets, level)
        data = g.wad_decompress(packed)
        doc = g.to_doc(data, level, "rac1")
        src = os.path.join(out, "levels-docs", f"level{level:02d}.json")
        os.makedirs(os.path.dirname(src), exist_ok=True)
        with open(src, "w") as f:
            json.dump(doc, f, indent=1)
        gm = gameplay_model.GameplayModel(src)
        gm.save()
        back = json.load(open(src))
        files = rac1_collision.rac1_mod_files(a.assets, back)
        with open(os.path.join(a.assets, "disc", "levels", f"level{level:02d}", "gameplay_pal.bin"), "rb") as f:
            pal = f.read()
        same = (g.from_doc(back) == data and sorted(files) == [f"levels/level{level:02d}/gameplay_ntsc.bin",
                                                               f"levels/level{level:02d}/gameplay_pal.bin"] and
                g.wad_decompress(files[f"levels/level{level:02d}/gameplay_ntsc.bin"]) == data and
                g.wad_decompress(files[f"levels/level{level:02d}/gameplay_pal.bin"]) == g.wad_decompress(pal))
        bad += say(same, f"{name}: its gameplay file through the document and the editor's model, byte-identical; the mod's "
                         f"files unedited: its gameplay file and the PAL one as the disc's, no data.wad")
        # the disc's run: which mobys spawn and stay where their records put them
        text, mem = run_level(a, a.assets, level, os.path.join(out, "levels-runs", f"disc{level:02d}"))
        sp = spawned_mobys(text, mem, level)
        recs = [r for k, _, r in g.instances(doc) if k == "moby"]
        still = [r for r in recs if r["uid"] in sp and
                 max(abs(v - w) for v, w in zip(struct.unpack_from("<3f", mem, sp[r["uid"]] + 0x10), r["position"])) < 1e-4]
        bad += say(bool(still), f"{name}: the disc's run, {len(sp)} mobys spawned of {len(recs)}, {len(still)} where their "
                                f"records put them at frame 1090")
        if not still:
            continue
        # three still mobys of three classes (without pvars first): the level's own code places a few itself
        mobs, classes = [], set()
        for r in sorted(still, key=lambda r: r["pvar_index"] >= 0):
            if r["class"] not in classes and len(mobs) < 3:
                mobs.append(r)
                classes.add(r["class"])
        moved_mobys = []
        for mob in mobs:
            ent = next(e for e in gm.entities() if e.kind == "moby" and e.record["uid"] == mob["uid"])
            p0 = list(ent.position())
            ent.move_by(1.0, 0, 0)
            moved_mobys.append((mob["uid"], mob["class"], p0, [p0[0] + 1.0, p0[1], p0[2]]))
        dw = rac1_collision.DataWad(open(os.path.join(a.assets, "disc", "levels", f"level{level:02d}", "data.wad"), "rb").read())
        st, sz = dw.collision_span()
        coll = rac1_collision.Collision(dw.data[st:st + sz])
        faces = coll.faces()
        points = dw.tie_class_points()
        tie = nf = None
        for e in gm.entities():
            if e.kind != "tie" or e.record["class"] not in points:
                continue
            on = rac1_collision.tie_faces_on(points[e.record["class"]], list(e.record["matrix"]), list(e.position()))
            nf = sum(1 for f, _ in faces if all(on(q) for q in f))
            if 0 < nf <= 64:
                tie = e
                break
        t0 = list(tie.position())
        tie.move_by(0, 0, 0.25)
        t1 = list(tie.position())
        shrub = next(e for e in gm.entities() if e.kind == "shrub")
        s0 = list(shrub.position())
        g.rac1_add_static(gm.doc, "shrub", shrub.index, (s0[0], s0[1], s0[2] + 1.0))
        gm.save()
        edited = json.load(open(src))
        files = rac1_collision.rac1_mod_files(a.assets, edited)
        wad = files.get(f"levels/level{level:02d}/data.wad")
        ok = wad is not None
        if ok:
            back = rac1_collision.DataWad(wad)
            st2, sz2 = back.collision_span()
            on = rac1_collision.tie_faces_on(points[tie.record["class"]], list(tie.record["matrix"]), t1)
            moved = sum(1 for f, _ in rac1_collision.Collision(back.data[st2:st2 + sz2]).faces() if all(on(q) for q in f))
            ok = moved >= nf
            where = "in its place" if st2 == st else f"moved to the asset data's end (+{len(back.data) - len(dw.data)} bytes)"
        bad += say(ok, f"{name}: edited (mobys uid {', '.join(str(m[0]) for m in moved_mobys)} moved 1 along x; tie class {tie.record['class']} raised 0.25 "
                       f"with its {nf} faces, {moved if wad else 0} where it now is, the collision block {where if wad else '?'}; "
                       f"a copy of shrub class {shrub.record['class']} 1 above it): {len(files)} disc files")
        for rel, b in files.items():
            path = os.path.join(mods, "levels-edit", "disc", rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as f:
                f.write(b)
        disc_mem[level] = mem
        want[level] = (name, moved_mobys, t0, t1, s0, [s0[0], s0[1], s0[2] + 1.0], sorted(files))
    for level, (name, moved_mobys, t0, t1, s0, s1, rels) in want.items():
        text, mem = run_level(a, assets, level, os.path.join(out, "levels-runs", f"mod{level:02d}"),
                              f"RAC1_MODS=1 RAC1_MODS_DIR={mods}")
        used = [r for r in rels if r.endswith("_pal.bin") or f"disc file {r} from levels-edit" in text]
        sp = spawned_mobys(text, mem, level)
        close = lambda p, q: max(abs(v - w) for v, w in zip(p, q)) < 1e-4
        new, kept, lost = [], [], []
        for uid, cls, p0, p1 in moved_mobys:
            at = struct.unpack_from("<3f", mem, sp[uid] + 0x10) if uid in sp else None
            (new if at and close(at, p1) else kept if at and close(at, p0) else lost).append(f"{uid} (class {cls})")
        # (a place counted in the whole memory, against the disc's run: another tie may stand at the same place, and the
        # game keeps more than one copy of a record's place)
        n3 = lambda m, p: m.count(struct.pack("<3f", *p))
        dm = disc_mem[level]
        ok = (len(used) == len(rels) and new and not lost and
              n3(mem, t1) > n3(dm, t1) and n3(mem, t0) < n3(dm, t0) and n3(mem, s1) > n3(dm, s1) and
              n3(mem, s0) == n3(dm, s0))
        bad += say(ok, f"{name}: the mod's run: its files used ({len(used)} of {len(rels)}, the PAL one not read at 60 Hz), "
                       f"mobys at their new place: {', '.join(new) or 'none'}"
                       f"{'; at the old one (placed by the level itself): ' + ', '.join(kept) if kept else ''}"
                       f"{'; elsewhere: ' + ', '.join(lost) if lost else ''}; in the game's memory at frame "
                       f"1090, against the disc's run, the tie's place more often where it is and less where it was, the "
                       f"shrub's copy's more often, its original's as often")
    return bad


def veldin_leg(a, out, name, what, edit, extra=""):
    import gameplay_model
    import rac3_gameplay
    bad = 0
    d = os.path.join(out, name)
    os.makedirs(d, exist_ok=True)
    private_assets(a.assets, os.path.join(d, "assets"))
    mods = os.path.join(d, "mods")
    shutil.rmtree(mods, ignore_errors=True)
    os.makedirs(os.path.join(mods, name))
    with open(os.path.join(mods, name, "mod.json"), "w") as f:
        f.write('{"name": "Editor test", "author": "arena_acceptance.py", "version": "1", '
                f'"description": "Veldin with {what}, through the engine\'s editor"}}\n')
    data = rac3_gameplay.wad_decompress(rac3_gameplay.rac1_gameplay_packed(a.assets, 0))
    doc = rac3_gameplay.to_doc(data, 0, "rac1")
    bad += say(rac3_gameplay.from_doc(doc) == data, "Veldin: its gameplay file as a document and back, byte-identical")
    src = os.path.join(d, "level00.json")
    with open(src, "w") as f:
        json.dump(doc, f, indent=1)
    gm = gameplay_model.GameplayModel(src)
    ok, check, *more_files = edit(gm, data)
    bad += ok
    gm.save()
    rel, disc = rac3_gameplay.rac1_disc_file(a.assets, gm.doc)
    files = [(rel, disc)] + list(more_files[0].items() if more_files else [])
    pal = rac3_gameplay.rac1_pal_disc_file(a.assets, gm.doc)  # (written for a 50 Hz player; the tours run at 60 Hz)
    for rel_, disc_ in files + [pal]:
        path = os.path.join(mods, name, "disc", rel_)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(disc_)
        print(f"      Veldin: cooked into the mod's disc/{rel_} ({len(disc_)} bytes, the disc's size)")
    run_sh = write_run_sh(a, d, os.path.join(d, "assets"))
    run_dir = os.path.join(d, "run")
    # (run_tours.py gives RAC1_MODS_DIR to the mod tours only)
    more = (f" RAC1_RAMHASH={run_dir}/ramhash RAC1_RAMDUMP=550,{run_dir}/ram550.bin" if extra == "RAMDUMP" else "")
    run_tour(a, run_sh, run_dir, "01_veldin_play", mods, f"RAC1_MODS=1 RAC1_MODS_DIR={mods}{more}")
    log = mods_lines(os.path.join(run_dir, "01_veldin_play.log"))
    for rel_, _ in files:
        used = [x for x in log if f"disc file {rel_} from {name}" in x]
        bad += say(bool(used), f"01_veldin_play: the log says the mod's file was used ({(used or ['no line'])[0]})")
    if not os.path.exists(os.path.join(run_dir, "01_veldin_play.r1bt")):
        tail = open(os.path.join(run_dir, "01_veldin_play.log"), "rb").read().decode("utf-8", "replace").splitlines()
        return bad + say(False, "01_veldin_play: no trace (" + next((x for x in reversed(tail) if "[fatal]" in x), "?") + ")")
    return bad + check(run_dir)


# The Arena's own test modes (RAC1_MOD_TEST, its plugin's test callback): each a part of the mod played headless. The
# parity layer runs them all; arena_menushot* and arena_resultshot are screenshots' (the same as arena_menu / a won banner).
ARENA_MODES = (["arena", "arena_near", "arena_win", "arena_lava", "arena_look", "arena_tower", "arena_fall", "arena_bombs",
                "arena_rail", "arena_course", "arena_fuga", "arena_go", "arena_mine_send", "arena_zap", "arena_texts",
                "arena_hubwalk", "arena_doom", "arena_resultshot", "arena_dump"] + [f"arena_ch{i}k" for i in range(20)])
PROBE = os.path.join(ENGINE, "tools", "checks", "sdk_probe")
ABI19 = os.path.join(PROFILE, "abi19")  # (rac1's header and cmake at ABI 19 as released, frozen when ABI 20 was appended)


def plugin_lines(log):
    """The plugins' own log lines ([mod <folder>] ...) and the mod layer's, the builds' paths written alike."""
    out = []
    with open(log, "rb") as f:
        for raw in f.read().replace(b"\0", b"").decode("utf-8", "replace").splitlines():
            if raw.startswith("[mod"):
                out.append(re.sub(r"[^\s(]*/(generated/mods|mods)/", r"<\1>/", raw))
    return out


def parity(a):
    """The same rac1 source built twice, with the engine it pins (--reference-game) and with this engine (--game): the
    Arena's every test mode and the SDK probe (tools/checks/sdk_probe: each ABI 19 service and callback the Arena does not
    use), the behaviour traces byte-identical and the plugins' log lines the same. Both plugins are built here with ABI 19's
    header as released (sdk/profiles/abi19) and given to both games as prebuilt (plugin/prebuilt/), each game's setup
    composing the Arena's level: the only difference between the two runs of a mode is the game's build (no regression).
    With --engine-arena the engine's game gets that Arena source (the typed one) built with the profile now: typed equals
    raw."""
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace  # noqa: E402  (the game's)
    def build(name, src, sdk, tag):
        tmp = os.path.join(out, "plugin-src", tag, name)
        shutil.rmtree(tmp, ignore_errors=True)
        shutil.copytree(src, tmp, ignore=shutil.ignore_patterns("prebuilt"))
        return build_plugin(tmp, sdk, os.path.join(out, "plugin-" + tag, name))

    # the reference's plugins: the Arena and the probe built with ABI 19's header as it was released (sdk/profiles/abi19);
    # the engine's game gets the same libraries, or (--engine-arena) its Arena built from that source with the profile now
    arena_src = os.path.join(os.path.abspath(a.mods), "night-arena", "plugin")
    ref = {"night-arena": build("night-arena", arena_src, ABI19, "abi19"),
           "sdk-probe": build("sdk-probe", os.path.join(PROBE, "plugin"), ABI19, "abi19")}
    eng = dict(ref)
    if a.engine_arena:
        eng["night-arena"] = build("night-arena", os.path.abspath(a.engine_arena), PROFILE, "engine")
    builds = {"reference": (os.path.abspath(a.reference_game), a.reference_assets, ref), "engine": (a.game, a.assets, eng)}
    bad = 0
    for b, (game, assets, libs) in builds.items():
        d = os.path.join(out, b)
        private_assets(assets, os.path.join(d, "assets"))
        mods = os.path.join(d, "mods")
        shutil.rmtree(mods, ignore_errors=True)
        shutil.copytree(os.path.join(os.path.abspath(a.mods), "night-arena"), os.path.join(mods, "night-arena"))
        shutil.copytree(PROBE, os.path.join(mods, "sdk-probe"))
        for name, lib in libs.items():
            pdir = os.path.join(mods, name, "plugin")
            shutil.rmtree(pdir)
            os.makedirs(os.path.join(pdir, "prebuilt"))
            shutil.copyfile(lib, os.path.join(pdir, "prebuilt", os.path.basename(lib)))
        # (the level composed from these mods' level/ by the game's own setup, the plugins copied)
        r = subprocess.run(f"cd {game} && env RAC1_DEBUG_TOOLS=1 RAC1_ASSETS={d}/assets RAC1_MODS_DIR={mods} "
                           f"./build/rac1-native --setup --level-mods", shell=True, capture_output=True, text=True)
        with open(os.path.join(d, "setup.log"), "w") as f:
            f.write(r.stdout + r.stderr)
        built = {n: os.path.join(d, "assets", "generated", "mods", n, "plugin", os.path.basename(libs[n])) for n in libs}
        bad += say(r.returncode == 0 and all(os.path.exists(p) and filecmp.cmp(p, libs[n], shallow=False)
                                             for n, p in built.items()),
                   f"{b}: the level composed by the game's setup, the prebuilt plugins taken as they are")
    builds = {b: (g, x) for b, (g, x, _) in builds.items()}
    scope = f"systemd-run --user --scope -q -p MemoryMax={a.memory} -p MemorySwapMax=0 -p RuntimeMaxSec=1800 " if a.memory else ""
    lock = f"flock {a.lock} " if a.lock else ""
    # (4200 frames: the Arena's level starts near frame 1500 of a run, after the title and the load, so a mode gets about
    # 2700 frames of play: past frame 420, where the challenges, the escape and the course begin)
    runs = [(m, f"RAC1_GOTO=night-arena@60 RAC1_SECTION_SYNC=1 RAC1_MOD_TEST={m}", 4200) for m in ARENA_MODES]
    runs += [("probe_veldin", "RAC1_GOTO=0@80", 1200)]
    only = set(a.only.split(",")) if a.only else None
    stopped = []
    for name, env, frames in runs:
        if only and name not in only:
            continue
        got = {}
        for b, (game, _) in builds.items():
            d = os.path.join(out, b)
            tr, log = os.path.join(d, name + ".r1bt"), os.path.join(d, name + ".log")
            subprocess.run(f"cd {game} && {lock}{scope}env RAC1_HEADLESS=1 RAC1_FRAMES={frames} RAC1_BEHAV_TRACE={tr} "
                           f"RAC1_NO_MOVIES=1 RAC1_MODS=1 RAC1_MOD_CODE=1 RAC1_DEBUG_TOOLS=1 RAC1_ASSETS={d}/assets "
                           f"RAC1_MODS_DIR={d}/mods {env} ./build/rac1-native > {log} 2>&1", shell=True)
            got[b] = (tr, plugin_lines(log) if os.path.exists(log) else [])
        (ta, la), (tb, lb) = got["reference"], got["engine"]
        if not (os.path.exists(ta) and os.path.exists(tb)):
            bad += say(False, f"{name}: no trace")
            continue
        fatal = {b: [l for l in open(os.path.join(out, b, name + ".log"), "rb").read().decode("utf-8", "replace")
                     .splitlines() if l.startswith("[fatal]")][:1] for b in builds}
        try:
            same, msg = verify_trace.compare_files(ta, tb, 0.0, 5)
            msg = msg.strip().splitlines()[-1][:60]
        except ValueError as e:  # (a run the game stopped: its last frame cut short; the same bytes on both is parity)
            same, msg = filecmp.cmp(ta, tb, shallow=False), f"cut short ({str(e).split(': ', 1)[-1]})"
            msg += ", byte-identical" if same else ", DIFFERENT"
        probe = sum("probe:" in l for l in lb)
        ok = same and la == lb and probe >= 30 and fatal["reference"] == fatal["engine"]
        bad += say(ok, f"{name}: trace {msg}; {len(lb)} plugin lines "
                       f"({probe} the probe's) {'the same' if la == lb else 'DIFFER'}")
        if fatal["engine"]:
            stopped.append(f"{name}: {fatal['engine'][0]}" + (" (the same with the reference engine)"
                                                             if fatal["reference"] == fatal["engine"] else ""))
    for line in stopped:
        print("NOTE  the game stopped in " + line, flush=True)
    return bad


def wasm(a):
    """The typed Arena (--engine-arena) as a WebAssembly mod on a game with tests/build/rac1/m14-wasm.patch: the same source
    built by the game's SDK and by sdk/wasm/build.sh, each given as prebuilt to the same game; every one of the Arena's test
    modes plays the same, the traces byte-identical and the plugin's lines the same (but the one that names its file)."""
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace  # noqa: E402  (the game's)
    src = os.path.abspath(a.engine_arena)
    libs = {"native": build_plugin(src, PROFILE, os.path.join(out, "plugin-native")),
            "wasm": os.path.join(out, "plugin-wasm", "rac1_mod.wasm")}
    os.makedirs(os.path.dirname(libs["wasm"]), exist_ok=True)
    r = subprocess.run([os.path.join(ENGINE, "sdk", "wasm", "build.sh"), libs["wasm"]] +
                       sorted(os.path.join(src, f) for f in os.listdir(src) if f.endswith(".c")), capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit("sdk/wasm/build.sh failed:\n" + r.stdout + r.stderr)
    bad = 0
    for b, lib in libs.items():
        d = os.path.join(out, b)
        private_assets(a.assets, os.path.join(d, "assets"))
        mods = os.path.join(d, "mods")
        shutil.rmtree(mods, ignore_errors=True)
        shutil.copytree(os.path.join(os.path.abspath(a.mods), "night-arena"), os.path.join(mods, "night-arena"))
        pdir = os.path.join(mods, "night-arena", "plugin")
        shutil.rmtree(pdir)
        os.makedirs(os.path.join(pdir, "prebuilt"))
        shutil.copyfile(lib, os.path.join(pdir, "prebuilt", os.path.basename(lib)))
        r = subprocess.run(f"cd {a.game} && env RAC1_DEBUG_TOOLS=1 RAC1_ASSETS={d}/assets RAC1_MODS_DIR={mods} "
                           f"./build/rac1-native --setup --level-mods", shell=True, capture_output=True, text=True)
        with open(os.path.join(d, "setup.log"), "w") as f:
            f.write(r.stdout + r.stderr)
        built = os.path.join(d, "assets", "generated", "mods", "night-arena", "plugin")
        held = sorted(f for f in os.listdir(built) if f.startswith("rac1_mod")) if os.path.isdir(built) else []
        bad += say(r.returncode == 0 and held == [os.path.basename(lib)] and
                   filecmp.cmp(os.path.join(built, held[0]), lib, shallow=False), f"{b}: the setup took {', '.join(held)}")
    scope = f"systemd-run --user --scope -q -p MemoryMax={a.memory} -p MemorySwapMax=0 -p RuntimeMaxSec=1800 " if a.memory else ""
    lock = f"flock {a.lock} " if a.lock else ""
    only = set(a.only.split(",")) if a.only else None
    for name in ARENA_MODES:
        if only and name not in only:
            continue
        lines, secs = {}, {}
        for b in libs:
            d = os.path.join(out, b)
            tr, log = os.path.join(d, name + ".r1bt"), os.path.join(d, name + ".log")
            t0 = time.time()
            subprocess.run(f"cd {a.game} && {lock}{scope}env RAC1_HEADLESS=1 RAC1_FRAMES=4200 RAC1_BEHAV_TRACE={tr} "
                           f"RAC1_NO_MOVIES=1 RAC1_MODS=1 RAC1_MOD_CODE=1 RAC1_DEBUG_TOOLS=1 RAC1_ASSETS={d}/assets "
                           f"RAC1_MODS_DIR={d}/mods RAC1_GOTO=night-arena@60 RAC1_SECTION_SYNC=1 RAC1_MOD_TEST={name} "
                           f"./build/rac1-native > {log} 2>&1", shell=True)
            secs[b] = time.time() - t0
            lines[b] = plugin_lines(log) if os.path.exists(log) else []
        ta, tb = (os.path.join(out, b, name + ".r1bt") for b in libs)
        if not (os.path.exists(ta) and os.path.exists(tb)):
            bad += say(False, f"{name}: no trace")
            continue
        try:
            same, msg = verify_trace.compare_files(ta, tb, 0.0, 5)
            msg = msg.strip().splitlines()[-1][:90]
        except ValueError as e:
            same, msg = filecmp.cmp(ta, tb, shallow=False), f"cut short ({str(e).split(': ', 1)[-1]})"
        wasm_loaded = any("rac1_mod.wasm, mod ABI" in l for l in lines["wasm"])
        la, lb = ([l.replace("rac1_mod.wasm", "rac1_mod.so") for l in lines[b]] for b in libs)
        own = sum(l.startswith("[mod night-arena]") for l in lb)
        bad += say(same and la == lb and wasm_loaded and own > 0,
                   f"{name}: trace {msg}; {own} lines of the mod's {'the same' if la == lb else 'DIFFER'}; "
                   f"{secs['native']:.0f} s native, {secs['wasm']:.0f} s wasm" + ("" if wasm_loaded else "; the wasm was NOT loaded"))
        if same and not a.keep:
            os.remove(ta)
            os.remove(tb)
    # a mod that goes wrong is stopped alone: its last line says why, the game plays to its last frame, the same as without it
    d = os.path.join(out, "wasm")
    mod = os.path.join(out, "mods-broken", "wasm-broken")
    os.makedirs(os.path.join(mod, "plugin", "prebuilt"), exist_ok=True)
    with open(os.path.join(mod, "mod.json"), "w") as f:
        json.dump({"name": "A broken mod", "author": "rac-engine checks", "version": "1", "description": "stops on purpose"}, f)
    subprocess.run([os.path.join(ENGINE, "sdk", "wasm", "build.sh"), os.path.join(mod, "plugin", "prebuilt", "rac1_mod.wasm"),
                    os.path.join(ENGINE, "tools", "checks", "wasm_broken", "broken.c")], check=True)
    subprocess.run(f"cd {a.game} && env RAC1_ASSETS={d}/assets RAC1_MODS_DIR={os.path.dirname(mod)} ./build/rac1-native "
                   f"--setup --mod-plugins", shell=True, capture_output=True)
    plain = None
    for how, why in (("none", None), ("pointer", "a text with no end"), ("trap", "unreachable"), ("raw", "ov: not for a WebAssembly mod"),
                     ("loop", "it ran too long")):
        if only and "broken" not in only:
            break
        tr, log = os.path.join(d, f"broken_{how}.r1bt"), os.path.join(d, f"broken_{how}.log")
        r = subprocess.run(f"cd {a.game} && {lock}{scope}env RAC1_HEADLESS=1 RAC1_FRAMES=1200 RAC1_BEHAV_TRACE={tr} RAC1_NO_MOVIES=1 "
                           f"RAC1_MODS=1 RAC1_MOD_CODE=1 RAC1_DEBUG_TOOLS=1 RAC1_ASSETS={d}/assets RAC1_GOTO=0@80 RAC1_MOD_TEST={how} "
                           f"RAC1_MODS_DIR={os.path.dirname(mod)} ./build/rac1-native > {log} 2>&1", shell=True)
        own = [l for l in plugin_lines(log) if l.startswith("[mod wasm-broken]")]
        plain = plain or tr
        same = filecmp.cmp(plain, tr, shallow=False)
        ok = r.returncode == 0 and same and len(own) > 2
        ok = ok and (not any("stopped" in l for l in own) if why is None else
                     why in own[-1] and sum("stopped" in l for l in own) == 1)
        bad += say(ok, f"a mod that goes wrong ({how}): exit {r.returncode}, trace {'the same' if same else 'DIFFERENT'}; "
                       f"{len(own)} lines, the last: {own[-1] if own else '(none)'}")
    return bad


def editmode(a):
    """The game's edit mode (docs/editor.md, "The in-game edit mode", step E1) on a game built with it
    (tests/build/rac1/m5-edit.patch): the Arena composed by the game's setup, then the game with --edit, driven through
    tools/editor/edit_link.py:
    - arena_entities: held at the first frame after the Arena's start, what the game lists against the level source
      (level.txt through tools/editor/level_model.py, its offset added): every object, moby, trigger of the level's main
      part and the hero at its place; the rest named (a section's, not loaded; kinds the game does not list yet; what the
      game or the plugin added);
    - arena_play: the same run held, stepped, asked for its entities, held again, then played to a frame: its behaviour
      trace byte-identical to the run without --edit (an edit session does not change the game);
    - arena_draw (E3): held, the picture drawn from the edit view (two views, two pictures; the same view, the same
      picture), and the overlay over it: a screenshot with it against one without differs only on its lines, which the
      game sends, and the gizmo stands where this check's own view puts the selected moby;
    - arena_preview (E4): held, a moby, an object and a trigger moved live (`preview`): in the game's memory those and
      nothing else; `revert` puts each back exactly; previewed again, `reload` loads the level again and holds after its
      start, the three back where the load puts them and the level the same as at the first hold;
    - arena_session, veldin_session (E5): the editor's own session (tools/editor/game_session.py) on a level mod and on one
      of the game's levels: an entity clicked in the picture and dragged by its gizmo with the mouse, the model following;
      Save, Cook and Reload without leaving the game: the files the same bytes as the editor's without the game, the level
      loaded again the same as in a game started on them (Veldin's with a tie raised: its data.wad first made while the
      game runs);
    - veldin_entities: Veldin's mobys against its gameplay file (tools/cook/rac3_gameplay.py): each uid there, at its
      place or named."""
    sys.path.insert(0, os.path.join(ENGINE, "tools", "editor"))
    sys.path.insert(0, os.path.join(ENGINE, "tools", "cook"))
    import edit_link  # noqa: E402
    import level_model  # noqa: E402
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    sys.path.insert(0, os.path.join(a.game, "tools", "behav_trace"))
    import verify_trace  # noqa: E402  (the game's)
    d = os.path.join(out, "game")
    private_assets(a.assets, os.path.join(d, "assets"))
    mods = os.path.join(d, "mods")
    shutil.rmtree(mods, ignore_errors=True)
    shutil.copytree(os.path.join(os.path.abspath(a.mods), "night-arena"), os.path.join(mods, "night-arena"))
    src = os.path.abspath(a.engine_arena) if a.engine_arena else os.path.join(mods, "night-arena", "plugin")
    tmp = os.path.join(out, "plugin-src")
    shutil.rmtree(tmp, ignore_errors=True)
    shutil.copytree(src, tmp, ignore=shutil.ignore_patterns("prebuilt"))
    lib = build_plugin(tmp, PROFILE, os.path.join(out, "plugin"))
    pdir = os.path.join(mods, "night-arena", "plugin")
    shutil.rmtree(pdir)
    os.makedirs(os.path.join(pdir, "prebuilt"))
    shutil.copyfile(lib, os.path.join(pdir, "prebuilt", os.path.basename(lib)))
    r = subprocess.run(f"cd {a.game} && env RAC1_DEBUG_TOOLS=1 RAC1_ASSETS={d}/assets RAC1_MODS_DIR={mods} "
                       f"./build/rac1-native --setup --level-mods", shell=True, capture_output=True, text=True)
    bad = say(r.returncode == 0, "the Arena composed by the game's setup")
    scope = f"systemd-run --user --scope -q -p MemoryMax={a.memory} -p MemorySwapMax=0 -p RuntimeMaxSec=1800 " if a.memory else ""
    lock = f"flock {a.lock} " if a.lock else ""
    base = (f"RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_DEBUG_TOOLS=1 RAC1_ASSETS={d}/assets RAC1_MODS_DIR={mods} ")
    arena = "RAC1_MODS=1 RAC1_MOD_CODE=1 RAC1_GOTO=night-arena@60 RAC1_SECTION_SYNC=1 "
    only = set(a.only.split(",")) if a.only else None

    games = []
    atexit.register(lambda: [os.killpg(g.pid, signal.SIGKILL) for g in games if g.poll() is None])

    def start(name, env, edit=True, frames=None):
        log = os.path.join(d, name + ".log")
        if os.path.exists(log):
            os.remove(log)
        tr = os.path.join(d, name + ".r1bt")
        # (an edit session ends when the editor says; RAC1_FRAMES bounds it all the same, should the check stop first)
        cmd = (f"cd {a.game} && exec {lock}{scope}env {base}{env}RAC1_BEHAV_TRACE={tr} "
               + f"RAC1_FRAMES={frames or 30000} " + "./build/rac1-native" + (" --edit 0" if edit else "")
               + f" > {log} 2>&1")
        p = subprocess.Popen(cmd, shell=True, start_new_session=True)  # (its own group: killed whole should the check stop)
        games.append(p)
        return p, log, tr

    def session(name, env):
        p, log, tr = start(name, env)
        link = edit_link.GameLink(edit_link.port_from_log(log), timeout=900)
        return p, log, tr, link

    def near(p, q, eps=2e-3):
        return all(abs(x - y) <= eps for x, y in zip(p, q))

    def pick_all(link, entities, label):
        """E2: for every entity with a shape, the edit view placed so that its centre falls at a point of the picture
        (its own place for each, the view turned a different way each time), and `pick` there. The camera's maths here is
        the editor's own (independent of the game's): the answer must be that entity, or one whose shape the ray meets
        too and as much under the cursor (its centre as near the ray for its size: checked here against that shape), never
        another. Returns (picked, occluded, wrong)."""
        entities = [e for e in entities if e.get("state", 0) >= 0]  # (a moby not in play: never picked)
        shaped = [e for e in entities if e.get("sphere") or e.get("hi")]
        got, occ, wrong = 0, [], []
        off_ok, off_wrong = 0, []

        def own_pick(cam, ray, ents):  # (this check's own pick: the least score of the shapes the ray meets, then the nearest)
            best = None
            for o in ents:
                t = edit_link.hit(cam, ray, o)
                if t is None:
                    continue
                k = (edit_link.ray_score(cam, ray, o), t, o)
                if best is None or k[:2] < best[:2]:
                    best = k
            return best

        for i, e in enumerate(shaped):
            if e.get("hi"):
                c = [(a + b) / 2 for a, b in zip(e["pos"], e["hi"])]
                size = max(abs(a - b) for a, b in zip(e["pos"], e["hi"]))
            else:
                c, size = e["sphere"][:3], e["sphere"][3]
            sx, sy = ((i * 37) % 13 - 6) / 10.0, ((i * 53) % 11 - 5) / 10.0   # (-0.6 .. 0.6, -0.5 .. 0.5)
            yaw, pitch, fov, aspect = (i * 47) % 360, -10.0 - (i * 7) % 40, 60.0, 16 / 9
            ray = edit_link.view_ray(yaw, pitch, fov, aspect, sx, sy)
            dist = max(3.0, 2.5 * size + 2.0)
            cam = [c[k] - dist * ray[k] for k in range(3)]
            link.request("camera", pos=cam, yaw=yaw, pitch=pitch, fov=fov, aspect=aspect)
            # (off its centre too: the point 0.6 of its size to the side, the answer the one this check's own pick takes)
            side = edit_link.view_ray(yaw, pitch, fov, aspect, sx + 0.6 * size / dist, sy)
            b = link.request("pick", x=sx + 0.6 * size / dist, y=sy)
            want = own_pick(cam, side, entities)
            if want is None and b.get("id") is None or want is not None and b.get("id") == want[2]["id"]:
                off_ok += 1
            elif want is not None and b.get("score") is not None and abs(b["score"] - want[0]) <= 1e-4 + 1e-5 * want[0]:
                off_ok += 1  # (two as much under the cursor)
            else:
                off_wrong.append(f"{e['id']} off its centre -> {b.get('id')} (score {b.get('score')}), this check's: "
                                 f"{want[2]['id'] if want else None} ({want[0] if want else None})")
            a = link.request("pick", x=sx, y=sy)
            if a.get("id") == e["id"]:
                got += 1
                continue
            # (the entity answered, by its id: of those with that id, an unnamed object's "" among them, the one the ray meets
            # nearest the answer's distance; the game's spheres are floats, so the distances agree to a share of themselves)
            t_target = edit_link.hit(cam, ray, e)
            hits = [t for t in (edit_link.hit(cam, ray, o) for o in entities if "t" in a and o["id"] == a.get("id")) if t is not None]
            t_other = min(hits, key=lambda t: abs(t - a["t"])) if hits else None
            eps = 1e-3 + 1e-5 * a.get("t", 0.0)
            s_target = edit_link.ray_score(cam, ray, e)
            if (t_other is not None and abs(t_other - a["t"]) <= eps
                    and (t_target is None or a.get("score", 1e30) <= s_target + 1e-4)):
                occ.append(f"{e['id']} with {a['id']} (its centre on the same ray)")
            else:
                wrong.append(f"{e['id']} -> {a.get('id')} (t {a.get('t')}, the target's {t_target}, the other's {t_other})")
        # (the sky: straight up from far above the level, nothing)
        top = max((x.get("sphere") or x["hi"])[2] + (x.get("sphere") or [0, 0, 0, 0])[3] for x in shaped) if shaped else 0
        link.request("camera", pos=[0.0, 0.0, top + 100.0], yaw=0.0, pitch=89.0)
        sky = link.request("pick", x=0.0, y=0.0)
        if sky.get("id") is not None:
            wrong.append(f"the sky -> {sky.get('id')}")
        if off_wrong:
            wrong.extend(off_wrong)
        print(f"NOTE  {label}: off their centre: {off_ok} of {len(shaped)} the same as this check's own pick", flush=True)
        print(f"NOTE  {label}: picks: {got} of {len(shaped)} the entity itself, {len(occ)} with another as much under the cursor "
              f"({occ[:6]}{' ...' if len(occ) > 6 else ''}), {len(wrong)} wrong {wrong[:6]}", flush=True)
        return got, occ, wrong, len(shaped)

    if not only or "arena_entities" in only:
        p, log, tr, link = session("arena_entities", arena)
        hello = link.request("hello")
        early = link.request("entities")
        link.request("play", until="level", id="night-arena")
        ev = link.wait_event("paused")
        got = link.request("entities")
        picks = pick_all(link, got.get("entities", []), "arena_entities")
        link.request("quit")
        link.close()
        p.wait()
        bad += say(not picks[2] and picks[0] * 10 >= picks[3] * 9,
                   f"arena_entities: a pick at each of the {picks[3]} entities' place in the edit view: {picks[0]} picked, "
                   f"{len(picks[1])} with another as much under the cursor, {len(picks[2])} wrong")
        with open(os.path.join(d, "arena_entities.json"), "w") as f:
            json.dump(got, f, indent=1)
        bad += say(hello.get("ok") and hello.get("game") == "rac1" and hello.get("frame") == 0 and hello.get("paused"),
                   f"hello: held at frame {hello.get('frame')}, {hello.get('game')}")
        bad += say(early.get("ok") is True, "entities answered while held before the first frame")
        model = level_model.LevelModel(os.path.join(mods, "night-arena", "level", "level.txt"))
        off = level_offset(os.path.join(mods, "night-arena", "level", "level.txt"))
        ents = got.get("entities", [])
        used = set()
        present, settled, missing, section, unlisted = [], [], [], [], {}
        for e in model.entities():
            kind = e.kind
            if e.section is not None:
                section.append(e)
                continue
            if kind not in ("object", "moby", "trigger", "hero", "rail", "checkpoint", "entry"):
                unlisted[kind] = unlisted.get(kind, 0) + 1
                continue
            pts = e.points() if hasattr(e, "points") else []
            where = [v + o for v, o in zip(pts[0], off)] if pts else None
            want_name = None
            if kind == "object":
                for arg in e.args:
                    if arg.startswith("name="):
                        want_name = arg[5:]
            if kind == "trigger":
                want_name = e.args[0]
                lo = [min(u, v) for u, v in zip(where, [v + o for v, o in zip(pts[1], off)])]

            def matches(g, eps):
                if kind in ("rail", "checkpoint", "entry"):
                    return g["id"] == f"{kind}:0:{e.args[0]}" and near(g["pos"], where, eps)
                if kind == "trigger":
                    return g["id"] == want_name and near(g["pos"], lo, eps)
                if kind == "object" and want_name is not None:
                    return g["id"] == want_name and near(g["pos"], where, eps)
                if kind in ("object", "moby"):
                    return g["class"] == e.args[0] and near(g["pos"], where, eps) and (kind != "object" or g["id"][:7] in ("", "object:"))
                return near(g["pos"], where, eps)

            hit = None
            # (exact first; then within a unit: placed where the source says, then moved by the game's code at its load -
            # a crate settled on the ground, the hero put at the level's arrival)
            for eps in (2e-3, 1.0):
                hit = next((i for i, g in enumerate(ents) if i not in used and g["kind"] == kind and matches(g, eps)), None)
                if hit is not None:
                    break
            if hit is None:
                missing.append(f"{e.id} {kind} {' '.join(e.args[:4])}")
            else:
                used.add(hit)
                if eps > 2e-3 and not near(ents[hit]["pos"], where if kind != "trigger" else ents[hit]["pos"]):
                    d3 = [round(g - w, 3) for g, w in zip(ents[hit]["pos"], where)]
                    settled.append(f"{e.id} {kind} {e.args[0] if e.args else ''} by {d3}")
                else:
                    present.append(e)
        extra = {}
        for i, g in enumerate(ents):
            if i not in used and not (g["kind"] == "moby" and g.get("state", 0) < 0):
                extra[g["kind"]] = extra.get(g["kind"], 0) + 1
        bad += say(ev.get("frame", 0) > 0 and not missing,
                   f"arena_entities: held at frame {ev.get('frame')} (the level's start); of the level source's main "
                   f"part {len(present)} at their place, {len(settled)} moved by their code at the load"
                   + (f", MISSING: {missing}" if missing else ""))
        if settled:
            print(f"NOTE  arena_entities: moved by their code at the load: {settled}", flush=True)
        print(f"NOTE  arena_entities: not in the main part ({len(section)}, a section's: loaded when entered); kinds "
              f"not listed yet {unlisted}; the game's beside them {extra} (the plugin's and the code's, the pools)",
              flush=True)

    if not only or "arena_play" in only:
        frames = 2200
        p, log, tr0 = start("arena_play_plain", arena, edit=False, frames=frames)
        p.wait()
        p, log, tr, link = session("arena_play", arena)
        link.request("step", n=7)
        link.wait_event("paused")
        held = link.request("hello")["frame"]
        link.request("play", until="level", id="night-arena")
        link.wait_event("paused")
        link.request("entities")
        # (E3: the picture drawn from the edit view and the overlay over it while held: the game the same once it plays)
        link.request("camera", pos=[0.0, 0.0, 40.0], yaw=30.0, pitch=-45.0)
        link.request("select", ids=["hero"])
        time.sleep(1.0)  # (held: host frames drawn, no game frame)
        link.request("step", n=3)
        link.wait_event("paused")
        link.request("entities")
        time.sleep(1.0)
        link.request("play", until=frames)
        end = link.wait_event("paused")
        link.request("quit")
        link.close()
        p.wait()
        try:
            same, msg = verify_trace.compare_files(tr0, tr, 0.0, 5)
            msg = msg.strip().splitlines()[-1][:70]
        except ValueError as e:
            same, msg = False, str(e)[:70]
        bad += say(same and held == 7 and end.get("frame") == frames,
                   f"arena_play: held at {held} after step 7, held twice in the level, played to {end.get('frame')}: "
                   f"trace against the run without --edit: {msg}")

    if not only or "arena_draw" in only:
        bad += draw_leg(session, os.path.join(d, "draw"), arena, edit_link)

    if not only or "arena_preview" in only:
        bad += preview_leg(session)

    if not only or "arena_session" in only or "veldin_session" in only:
        bad += session_legs(a, d, os.path.join(mods, "night-arena"), scope, only, games)

    if not only or "veldin_entities" in only:
        doc = os.path.join(d, "veldin.json")
        subprocess.run([sys.executable, os.path.join(ENGINE, "tools", "cook", "rac3_gameplay.py"), "rac1-to-json",
                        os.path.join(d, "assets"), "0", doc], check=True, capture_output=True)
        import gameplay_model  # noqa: E402
        want = {e.record["uid"]: (e.record["class"], e.position())
                for e in gameplay_model.GameplayModel(doc).entities() if e.kind == "moby"}
        p, log, tr, link = session("veldin_entities", "RAC1_MODS=0 RAC1_GOTO=0@80 ")
        link.request("play", until="level", id=0)
        ev = link.wait_event("paused")
        got = link.request("entities")
        picks = pick_all(link, got.get("entities", []), "veldin_entities")
        link.request("quit")
        link.close()
        p.wait()
        bad += say(not picks[2] and picks[0] * 10 >= picks[3] * 9,
                   f"veldin_entities: a pick at each of the {picks[3]} entities' place in the edit view: {picks[0]} picked, "
                   f"{len(picks[1])} with another as much under the cursor, {len(picks[2])} wrong")
        with open(os.path.join(d, "veldin_entities.json"), "w") as f:
            json.dump(got, f, indent=1)
        # (the level's mobys by their id, "moby:<uid>"; the code's spawned ones are "moby@<slot>")
        by_uid = {int(g["id"].split(":")[1]): g for g in got.get("entities", [])
                  if g["kind"] == "moby" and g["id"].startswith("moby:")}
        spawned = sum(1 for g in got.get("entities", []) if g["kind"] == "moby" and g["id"].startswith("moby@")
                      and g.get("state", 0) >= 0)
        # (held the frame after the level's start: its mobys' code has run once. A crate or a bolt box drops onto the
        # ground (its x and y kept, its z by up to 2); birds, the ship, the debris move on their own)
        at, settled, moved, gone, wrong = 0, 0, [], [], []
        moved_classes = collections.Counter()
        for uid, (cls, pos) in sorted(want.items()):
            g = by_uid.get(uid)
            if g is None or g.get("state", 0) < 0:
                gone.append(uid)
            elif str(cls) != g["class"]:
                wrong.append(uid)
            elif near(g["pos"], pos):
                at += 1
            elif near(g["pos"][:2], pos[:2]) and abs(g["pos"][2] - pos[2]) <= 2.1:
                settled += 1
            else:
                moved.append(f"{uid} (class {cls})")
                moved_classes[cls] += 1
        extra = sum(1 for uid, g in by_uid.items() if uid not in want and g.get("state", 0) >= 0) + spawned
        bad += say(ev.get("frame", 0) > 0 and not wrong and not gone and (at + settled) * 3 >= len(want) * 2,
                   f"veldin_entities: {len(want)} mobys in the gameplay file, each found by its uid with its class: {at} at "
                   f"their place, {settled} dropped to the ground, {len(moved)} moved by their code, {len(gone)} not in "
                   f"play, {len(wrong)} of another class; {extra} the game's beside them")
        if moved or gone:
            print(f"NOTE  veldin_entities: moved by class {dict(moved_classes)}; not in play "
                  f"{gone[:12]}{' ...' if len(gone) > 12 else ''}", flush=True)
    return bad


def session_legs(a, d, arena_mod, scope, only, games):
    """E5 (docs/editor.md): the editor's session with the game, from the click to the level loaded again."""
    import edit_link
    import game_session
    import gameplay_model
    import level_model
    import rac3_gameplay
    prefix = scope.split()
    headless = dict(RAC1_HEADLESS="1", RAC1_NO_MOVIES="1", RAC1_DEBUG_TOOLS="1", RAC1_FRAMES="30000", RAC1_MOD_CODE="1",
                    RAC1_SECTION_SYNC="1")
    bad = 0

    def wait(s, state, label, seconds=900):
        """poll() until the session is `state`; what it told on the way."""
        told, t0 = [], time.time()
        while s.state != state or not told:
            told += s.poll()
            if s.proc is not None and s.proc not in games:
                games.append(s.proc)
            if any(w in ("error", "closed") for w, _ in told) or time.time() - t0 > seconds:
                raise RuntimeError(f"{label}: not {state}: {s.state}, {told}")
            time.sleep(0.02)
        return told

    def events(s, what, seconds=30):
        t0 = time.time()
        while time.time() - t0 < seconds:
            for w, v in s.poll():
                if w == what:
                    return True, v
            time.sleep(0.02)
        return False, None

    def listing(s):
        return {e["id"]: e for e in s.link.request("entities")["entities"] if e["id"] and e.get("state", 0) >= 0}

    def drawn(s):  # (a picture drawn since: the view and the selection asked for are in it)
        n, t0 = s.link.request("overlay")["pictures"], time.time()
        while s.link.request("overlay")["pictures"] < n + 2 and time.time() - t0 < 60:
            time.sleep(0.02)
        return s.link.request("overlay")

    def drag(s, ent, axis, by):
        """The entity clicked in the picture, then dragged `by` along an axis by its arrow: (clicked is ent, told moved,
        how far the model's went, how far the game's)."""
        gid = s.game_id(ent)
        g = listing(s)[gid]
        c = g["sphere"][:3]
        yaw, pitch, dist = 35.0, -30.0, max(10.0, 4 * g["sphere"][3])
        ray = edit_link.view_ray(yaw, pitch, 60.0, 1.0, 0.0, 0.0)
        cam = [c[k] - dist * ray[k] for k in range(3)]
        s.link.request("camera", pos=cam, yaw=yaw, pitch=pitch)
        o = drawn(s)
        w, h = o["picture"]
        aspect = s.link.request("camera")["picture"]["aspect"]

        def pixel(p):
            x, y = edit_link.view_point(cam, yaw, pitch, 60.0, aspect, p)
            return {"x": (x + 1) / 2 * w, "y": (1 - y) / 2 * h}

        s.link.request("mouse", left=True, **pixel(c))
        s.link.request("mouse", left=False, **pixel(c))
        _, clicked = events(s, "picked")
        drawn(s)
        at = list(g["pos"])
        size = 0.12 * sum((at[k] - cam[k]) * ray[k] for k in range(3))
        hold, to = list(at), list(at)
        hold[axis] += 0.6 * size
        to[axis] += 0.6 * size + by
        r = s.link.request("mouse", left=True, **pixel(hold))
        for part in (0.3, 0.7, 1.0):
            q = [x + part * (y - x) for x, y in zip(hold, to)]
            s.link.request("mouse", left=True, **pixel(q))
        before = ent.position()
        s.link.request("mouse", left=False, **pixel(to))
        _, told = events(s, "moved")
        after = told.position() if told is not None else before
        now = listing(s)[gid]["pos"]
        return (clicked is not None and s.key(clicked) == s.key(ent) and r.get("drag") == gid, told is not None and s.key(told) == s.key(ent),
                [y - x for x, y in zip(before, after)], [y - x for x, y in zip(g["pos"], now)])

    def along(v, axis, by, eps=0.02):
        return all(abs(x - (by if k == axis else 0.0)) <= eps for k, x in enumerate(v))

    def tree(top, skip=()):
        out = {}
        for base, _, names in os.walk(top):
            for n in names:
                if n not in skip:
                    with open(os.path.join(base, n), "rb") as f:
                        out[os.path.relpath(os.path.join(base, n), top)] = f.read()
        return out

    def same_level(x, y, eps=1e-2):
        shared = [i for i in x if i in y]
        off = [i for i in shared if max(abs(p - q) for p, q in zip(x[i]["pos"], y[i]["pos"])) > eps]
        return len(shared), [i for i in set(x) ^ set(y)], off

    look_result = {}

    def in_picture(s, ids):
        """Which of the mobys `ids` the held picture shows, looked at from near: the middle of the picture with the moby there
        against the same one with it moved away, a game frame on (the edit view is not the game's camera: what the game
        itself leaves out of its picture, far or behind it, has to be in this one)."""
        from PIL import Image, ImageChops
        here = listing(s)
        ray = edit_link.view_ray(60.0, -28.0, 60.0, 1.0, 0.0, 0.0)

        def look(i):
            c, size = here[i]["sphere"][:3], here[i]["sphere"][3]
            s.link.request("camera", pos=[c[k] - max(4.0, 5 * size) * ray[k] for k in range(3)], yaw=60.0, pitch=-28.0)
            drawn(s)
            path = os.path.join(os.path.dirname(s.log), "seen.ppm")
            if os.path.exists(path):
                os.remove(path)
            s.link.request("shot", file=path)
            s.link.wait_event("shot")
            im = Image.open(path).convert("RGB")
            w, h = im.size
            return im.crop((w // 2 - h // 40, h // 2 - h // 40, w // 2 + h // 40, h // 2 + h // 40))

        s.link.request("select", ids=[])
        there = [look(i) for i in ids]
        for i in ids:
            s.link.request("preview", id=i, pos=[here[i]["pos"][0], here[i]["pos"][1], here[i]["pos"][2] + 300.0])
        s.link.request("step")
        out = []
        for i, a_ in zip(ids, there):
            d_ = list(ImageChops.difference(a_, look(i)).convert("L").tobytes())
            if sum(x > 8 for x in d_) > 0.3 * len(d_):
                out.append(i)
        s.link.request("revert")
        return out

    def sky_sides(s):
        """How much of the sky is there on the four sides, seen from 40 units over Ratchet: the part of the picture's top
        third that is not the clear colour (nearly black), the least of the four."""
        from PIL import Image
        p = s.link.request("entities")["entities"][0]["pos"]
        out = []
        for yaw in (0.0, 90.0, 180.0, 270.0):
            s.link.request("camera", pos=[p[0], p[1], p[2] + 40.0], yaw=yaw, pitch=0.0)
            drawn(s)
            path = os.path.join(os.path.dirname(s.log), "seen.ppm")
            if os.path.exists(path):
                os.remove(path)
            s.link.request("shot", file=path)
            s.link.wait_event("shot")
            im = Image.open(path).convert("L")
            top = im.crop((0, im.size[1] // 8, im.size[0], im.size[1] * 3 // 8)).tobytes()
            out.append(sum(x > 16 for x in top) / len(top))
        return min(out)

    def fresh(model, mod, assets, level, label, again=False, look=None):
        """A game started on the same files: its level at its start, or (again) loaded again without an edit."""
        s = game_session.GameSession(model, a.game, assets, mod, level=level, env=headless, prefix=prefix)
        s.start()
        wait(s, "held", label)
        if again:
            s.cook_and_reload()
            wait(s, "held", label + ", reload")
        out = listing(s)
        if look is not None:
            ids = look(out)
            got = in_picture(s, ids)
            print(f"NOTE  {label}: of {len(ids)} mobys away from the game's camera, the held picture shows {len(got)}; not {[i for i in ids if i not in got]}")
            look_result[label] = (ids, got, sky_sides(s))
        s.close()
        return out

    # ---- a level mod ----
    if not only or "arena_session" in only:
        top = os.path.join(d, "session-arena")
        shutil.rmtree(top, ignore_errors=True)
        for w in ("edit", "plain"):
            shutil.copytree(arena_mod, os.path.join(top, w, "mods", "night-arena"))
            private_assets(a.assets, os.path.join(top, w, "assets"))
            r = subprocess.run([os.path.join(a.game, "build", "rac1-native"), "--setup", "--level-mods"], cwd=a.game,
                               capture_output=True, text=True, env=dict(os.environ, RAC1_DEBUG_TOOLS="1",
                               RAC1_ASSETS=os.path.join(top, w, "assets"), RAC1_MODS_DIR=os.path.join(top, w, "mods")))
            if r.returncode != 0:
                return bad + say(False, f"arena_session: the Arena's setup: {(r.stdout + r.stderr)[-300:]}")
        mod, assets = os.path.join(top, "edit", "mods", "night-arena"), os.path.join(top, "edit", "assets")
        model = level_model.open_model(os.path.join(mod, "level", "level.txt"))
        s = game_session.GameSession(model, a.game, assets, mod, env=headless, prefix=prefix)
        s.start()
        wait(s, "held", "arena_session")
        main = [e for e in model.entities() if e.section is None and e.kind in ("object", "moby", "trigger", "path", "hero", "rail",
                                                                                    "checkpoint", "entry")]
        named = [e for e in main if s.game_id(e)]
        bad += say(len(named) == len(main), f"arena_session: {len(named)} of the {len(main)} main-part entities named in the game")
        ent = next(e for e in model.entities() if e.kind == "moby" and e.position() == (12.0, -24.5, 0.5))
        start = listing(s)[s.game_id(ent)]["pos"]
        clicked, told, moved, shown = drag(s, ent, 0, 2.0)
        bad += say(clicked and told and along(moved, 0, 2.0) and along(shown, 0, 2.0),
                   f"arena_session: clicked in the picture and dragged 2 along x by its arrow: the model's line moved "
                   f"{[round(v, 3) for v in moved]}, the game's object {[round(v, 3) for v in shown]}")
        ent = next(e for e in model.entities() if s.key(e) == s.key(ent))
        line = ent.text()
        # (what the edit view marks: a rail, an entry, dragged the same way; the marks back with revert, then put again)
        marks = []
        for kind, name, axis, by in (("rail", "ritorno", 2, 1.5), ("entry", "rientro", 0, -1.0)):
            m = next(e for e in main if e.kind == kind and e.args[0] == name)
            before = listing(s)[s.game_id(m)]
            on, heard, went, seen = drag(s, m, axis, by)
            now = listing(s)[s.game_id(m)]
            whole = all(along([y - x for x, y in zip(p, q)], axis, went[axis]) for p, q in zip(before.get("points", []), now.get("points", [])))
            marks.append((s.game_id(m), axis, went[axis], before))
            bad += say(on and heard and along(went, axis, by) and along(seen, axis, by) and whole,
                       f"arena_session: {s.game_id(m)} clicked and dragged {by} by its arrow: {[round(v, 3) for v in went]} in the "
                       f"level's line, {[round(v, 3) for v in seen]} in the game's view{', all its points' if before.get('points') else ''}")
        s.link.request("revert")
        back = listing(s)
        bad += say(all(back[i]["pos"] == b["pos"] and back[i].get("points") == b.get("points") for i, _, _, b in marks),
                   "arena_session: revert: the rail and the entry marked where the game has them")
        pid = s.proc.pid
        s.cook_and_reload()
        wait(s, "held", "arena_session, reload")
        again = listing(s)
        gid = s.game_id(next(e for e in model.entities() if e.text() == line))
        there = again.get(gid, {}).get("pos", [0, 0, 0])
        bad += say(s.proc.pid == pid and along([y - x for x, y in zip(start, there)], 0, moved[0]),
                   f"arena_session: saved, composed and loaded again in the same game: {gid} {[round(v, 3) for v in start]} -> "
                   f"{[round(v, 3) for v in there]}")
        off = [(i, along([y - x for x, y in zip(b["pos"], again[i]["pos"])], axis, by)) for i, axis, by, b in marks]
        bad += say(all(o for _, o in off), f"arena_session: and the rail and the entry where they were dragged to {off}")
        s.close()
        # the editor without the game: the same level's source, the game's setup run
        shutil.copyfile(model.path, os.path.join(top, "plain", "mods", "night-arena", "level", "level.txt"))
        subprocess.run([os.path.join(a.game, "build", "rac1-native"), "--setup", "--level-mod", "night-arena"], cwd=a.game,
                       capture_output=True, env=dict(os.environ, RAC1_DEBUG_TOOLS="1", RAC1_ASSETS=os.path.join(top, "plain", "assets"),
                                                     RAC1_MODS_DIR=os.path.join(top, "plain", "mods")))
        x, y = (tree(os.path.join(top, w, "assets", "generated", "mods", "night-arena"), ("compose.log",)) for w in ("edit", "plain"))
        differ = sorted(k for k in set(x) | set(y) if x.get(k) != y.get(k))
        bad += say(len(x) > 2 and not differ, f"arena_session: the build's {len(x)} files the same bytes as the editor's without "
                                              f"the game{', but ' + str(differ) if differ else ''}")
        new = fresh(model, mod, assets, None, "arena_session, a new game", look=lambda g: ["moby:%d" % k for k in range(1, 11)])
        n, apart, off = same_level(again, new)
        ids, got, sky = look_result["arena_session, a new game"]
        bad += say(got == ids, f"arena_session: the Arena's crates in the held picture, seen from near with the game's camera at Ratchet's: {len(got)} of {len(ids)}")
        bad += say(n > 50 and not apart and not off, f"arena_session: the level loaded again against a game started on it: {n} "
                                                     f"entities, {len(apart)} in one only {apart[:5]}, {len(off)} elsewhere {off[:5]}")

    # ---- one of the game's own levels ----
    if not only or "veldin_session" in only:
        top = os.path.join(d, "session-veldin")
        shutil.rmtree(top, ignore_errors=True)
        assets = os.path.join(d, "assets")
        os.makedirs(os.path.join(top, "mods"))
        data = rac3_gameplay.wad_decompress(rac3_gameplay.rac1_gameplay_packed(a.assets, 0))
        paths = [os.path.join(top, n + ".json") for n in ("level00", "plain")]
        for path in paths:
            with open(path, "w") as f:
                json.dump(rac3_gameplay.to_doc(data, 0, "rac1"), f, indent=1)
        mod = os.path.join(top, "mods", "level00-edit")
        model = gameplay_model.GameplayModel(paths[0])
        s = game_session.GameSession(model, a.game, assets, mod, level=0, env=headless, prefix=prefix)
        s.start()
        wait(s, "held", "veldin_session")
        wad = os.path.join(mod, "disc", "levels", "level00", "data.wad")
        none_yet = not os.path.exists(wad)
        first = listing(s)
        at = (140.92303466796875, 136.709716796875, 42.5)
        ent = next(e for e in model.entities() if e.kind == "moby" and e.record["class"] == 1060 and e.position() == at)
        uid = ent.record["uid"]
        clicked, told, moved, shown = drag(s, ent, 1, 2.0)
        bad += say(clicked and told and along(moved, 1, 2.0) and along(shown, 1, 2.0),
                   f"veldin_session: moby uid {uid} clicked in the picture and dragged 2 along y by its arrow: the record moved "
                   f"{[round(v, 3) for v in moved]}, the game's object {[round(v, 3) for v in shown]}")
        # a tie and a shrub: named by their place, clicked where nothing else is met, dragged, seen moved in the picture;
        # then put back as they were (the cook below is the moby's and the landing pad's)
        named = {k: [e for e in model.entities() if e.kind == k and s.game_id(e)] for k in ("tie", "shrub")}
        there = {k: sum(g["kind"] == k for g in first.values()) for k in named}
        bad += say(all(len(named[k]) == there[k] == sum(e.kind == k for e in model.entities()) > 100 for k in named),
                   f"veldin_session: the document's ties and shrubs named in the game: {({k: len(v) for k, v in named.items()})} of {there}")
        ray = edit_link.view_ray(35.0, -30.0, 60.0, 1.0, 0.0, 0.0)

        def alone(e):  # (no other kind's sphere on the click's ray, nor any on the gizmo's)
            c, r = first[s.game_id(e)]["sphere"][:3], first[s.game_id(e)]["sphere"][3]
            if not 1.0 < r < 4.0:
                return False
            for g in first.values():
                if g["kind"] in named or "sphere" not in g:
                    continue
                v = [x - y for x, y in zip(g["sphere"][:3], c)]
                t = sum(x * y for x, y in zip(v, ray))
                if sum((x - t * y) ** 2 for x, y in zip(v, ray)) ** 0.5 < g["sphere"][3] + 0.5:
                    return False
            return True

        for kind in named:
            one = next(e for e in named[kind] if alone(e))
            was_at = list(one.record["position"])
            clicked, told, went, shown = drag(s, one, 0, 2.0)
            seen_it = in_picture(s, [s.game_id(one)])
            bad += say(clicked and told and along(went, 0, 2.0) and along(shown, 0, 2.0) and len(seen_it) == 1,
                       f"veldin_session: {kind} {s.game_id(one)} (class {one.record['class']}) clicked and dragged 2 along x by its arrow: the record "
                       f"{[round(v, 3) for v in went]}, the game's {[round(v, 3) for v in shown]}; {'seen' if seen_it else 'NOT seen'} in the picture")
            one.record["position"][:] = was_at
            s.link.request("revert")
            back = listing(s)[s.game_id(one)]["pos"]
            bad += say(max(abs(x - y) for x, y in zip(back, first[s.game_id(one)]["pos"])) < 1e-4, f"veldin_session: {kind} back at its place by revert")
            s.preview(ent, moved)  # (the revert took the moby back too)
        pad_at = (130.8, 117.4, 31.2)

        def pad(m):
            return next(e for e in m.entities() if e.kind == "tie" and e.record["class"] == 2260 and
                        max(abs(p - q) for p, q in zip(e.position(), pad_at)) < 0.1)

        pad(model).move_by(0, 0, 0.5)
        s.link.request("step", n=60)
        t0 = time.time()
        while s.link.request("hello")["paused"] is False and time.time() - t0 < 60:
            time.sleep(0.05)
        stood = listing(s)["hero"]["pos"]
        s.cook_and_reload()
        wait(s, "held", "veldin_session, reload")
        again = listing(s)
        s.link.request("step", n=60)
        t0 = time.time()
        while s.link.request("hello")["paused"] is False and time.time() - t0 < 60:
            time.sleep(0.05)
        stands = listing(s)["hero"]["pos"]
        s.close()
        with open(s.log, "rb") as f:
            log = f.read().decode("utf-8", "replace")
        used = "disc file levels/level00/data.wad from level00-edit" in log
        went = [y - x for x, y in zip(first["moby:%d" % uid]["pos"], again["moby:%d" % uid]["pos"])]
        bad += say(none_yet and os.path.exists(wad) and used and along(went, 1, moved[1]),
                   f"veldin_session: saved, cooked and loaded again in the same game: the moby {[round(v, 3) for v in went]} from "
                   f"where it was; data.wad, first made while the game ran (a tie raised with its collision), "
                   f"{'read' if used else 'NOT read'}")
        bad += say(abs(stands[2] - stood[2] - 0.5) < 0.05,
                   f"veldin_session: Ratchet on the raised landing pad: z {stood[2]:.3f} -> {stands[2]:.3f}")
        # the editor without the game: the same edits in a document of its own, cooked
        plain = gameplay_model.GameplayModel(paths[1])
        next(e for e in plain.entities() if e.kind == "moby" and e.position() == at).move_by(*[round(v, 3) for v in moved])
        pad(plain).move_by(0, 0, 0.5)
        plain.save()
        plain.cook(assets, os.path.join(top, "plain-mod"))
        x, y = tree(os.path.join(mod, "disc")), tree(os.path.join(top, "plain-mod", "disc"))
        bad += say(len(x) == 3 and x == y, f"veldin_session: the mod's {len(x)} disc files the same bytes as the editor's without the game")
        # (the reference loads the level again too: a game's start plays Veldin's opening, with its own mobys, a level change does not)
        new = fresh(model, mod, assets, 0, "veldin_session, a new game", again=True, look=lambda g: sorted(
            (i for i, e in g.items() if e["kind"] == "moby" and "sphere" in e and max(abs(p - q) for p, q in zip(e["pos"], g["hero"]["pos"])) > 60.0))[::5][:40])
        n, apart, off = same_level(again, new)
        ids, got, sky = look_result["veldin_session, a new game"]
        bad += say(len(got) >= 20, f"veldin_session: of {len(ids)} mobys over 60 units from Ratchet, {len(got)} in the held picture, seen from near")
        bad += say(sky > 0.95, f"veldin_session: the sky on all four sides of the held picture, not only where the game looked: {sky:.0%} at least")
        bad += say(n > 200 and not apart and not off, f"veldin_session: the level loaded again against one loaded again in a game started on it: {n} "
                                                      f"entities, {len(apart)} in one only {apart[:5]}, {len(off)} elsewhere {off[:5]}")
    return bad


def preview_leg(session):
    """E4 (docs/editor.md): live edits in the game's memory, undone by revert and by a reload of the level."""
    p, log, tr, link = session("arena_preview", "RAC1_MODS=1 RAC1_MOD_CODE=1 RAC1_GOTO=night-arena@60 RAC1_SECTION_SYNC=1 ")
    link.request("play", until="level", id="night-arena")
    first = link.wait_event("paused")

    def listing():
        return {e["id"]: e for e in link.request("entities").get("entities", [])
                if e["id"] and e["kind"] != "hero" and e.get("state", 0) >= 0}

    def near(p, q, eps=1e-3):
        return all(abs(x - y) <= eps for x, y in zip(p, q))

    l0 = listing()
    chosen = [next(e for e in l0.values() if e["kind"] == k and (k != "moby" or e["id"].startswith("moby:")))
              for k in ("moby", "object", "trigger") if any(e["kind"] == k for e in l0.values())]
    moves = {}
    errs = []
    for e in chosen:
        to = [e["pos"][0] + 1.5, e["pos"][1] - 1.0, e["pos"][2] + 2.0]
        args = {"pos": to}
        if "yaw" in e:
            args["yaw"] = 0.5 if abs(e["yaw"] - 0.5) > 0.1 else -0.5
        r = link.request("preview", id=e["id"], **args)
        if not r.get("ok"):
            errs.append(f"{e['id']}: {r.get('error')}")
        moves[e["id"]] = args
    l1 = listing()
    moved_right = [i for i, m in moves.items() if i in l1 and near(l1[i]["pos"], m["pos"])
                   and ("yaw" not in m or abs(l1[i]["yaw"] - m["yaw"]) < 1e-4)]
    others = [i for i in l0 if i not in moves and i in l1 and not near(l0[i]["pos"], l1[i]["pos"])]
    bad = say(not errs and len(moved_right) == len(moves) == len(chosen) and len(chosen) == 3 and not others,
              f"arena_preview: held at frame {first.get('frame')}, {sorted(moves)} moved live: {len(moved_right)} where "
              f"asked (place and yaw), {len(others)} others moved {others[:5]} {errs}")
    rv = link.request("revert")
    l2 = listing()
    back = [i for i in l0 if i in l2 and near(l0[i]["pos"], l2[i]["pos"], 0.0) and l0[i].get("yaw") == l2[i].get("yaw")]
    bad += say(len(back) == len(l0) == len(l2) and len(rv.get("reverted", [])) == len(moves),
               f"arena_preview: revert: {len(back)} of {len(l0)} entities exactly where they were, "
               f"{len(rv.get('reverted', []))} put back")
    for i, m in moves.items():
        link.request("preview", id=i, **m)
    link.events.clear()  # (the level_loaded events of the start: not the reload's)
    rl = link.request("reload")
    loaded = link.wait_event("level_loaded")
    held = link.wait_event("paused")
    l3 = listing()
    home = [i for i in moves if i in l3 and near(l3[i]["pos"], l0[i]["pos"], 1e-2)]
    same = [i for i in l0 if i in l3 and near(l0[i]["pos"], l3[i]["pos"], 1e-2)]
    link.request("step", n=60)
    after = link.wait_event("paused")
    link.request("quit")
    link.close()
    p.wait()
    bad += say(rl.get("ok") and loaded.get("level_id") == "night-arena" and len(home) == len(moves)
               and len(same) * 10 >= len(l0) * 9 and after.get("frame", 0) == held.get("frame", 0) + 60,
               f"arena_preview: reload: the level loaded again (level_loaded {loaded.get('level_id')}), held at frame "
               f"{held.get('frame')}; the {len(moves)} previewed {len(home)} back where the load puts them; of the level's "
               f"{len(l0)} entities {len(same)} where the first load put them; 60 frames on, it plays")
    return bad


def draw_leg(session, out, arena, edit_link):
    """E3 (docs/editor.md): the Arena held at its start; the edit view drives the picture; the overlay's lines and nothing
    else differ between a screenshot with it and one without."""
    import numpy as np
    os.makedirs(out, exist_ok=True)
    p, log, tr, link = session("arena_draw", arena)
    link.request("play", until="level", id="night-arena")
    link.wait_event("paused")
    ents = [e for e in link.request("entities").get("entities", []) if e.get("state", 0) >= 0]
    hero = next(e for e in ents if e["kind"] == "hero")
    # (the selection: the hero, the nearest object and moby to it, a trigger and a path when the level has them)
    def dist(e):
        return sum((a - b) ** 2 for a, b in zip(e["pos"], hero["pos"]))
    pick = [hero]
    for kind in ("object", "moby", "trigger", "path"):
        near_ones = sorted((e for e in ents if e["kind"] == kind and e["id"]), key=dist)
        if near_ones:
            pick.append(near_ones[0])
    ids = [e["id"] for e in pick]
    moby = next((e for e in pick if e["kind"] in ("moby", "object")), hero)
    shots = {}

    def shot(name):
        f = os.path.join(out, name + ".ppm")
        if os.path.exists(f):
            os.remove(f)
        link.request("shot", file=f)
        ev = link.wait_event("shot")
        w, h, rgb = edit_link.read_ppm(f)
        shots[name] = np.frombuffer(rgb, dtype=np.uint8).reshape(h, w, 3).astype(np.int16)
        return ev

    # view A: from behind and above the hero, looking at the selected moby; view B: turned 90 degrees
    c = moby["pos"]
    import math
    yaw = math.degrees(math.atan2(c[1] - hero["pos"][1], c[0] - hero["pos"][0])) if moby is not hero else 0.0
    pitch = -25.0
    back = 9.0
    cam_a = [c[0] - back * math.cos(math.radians(pitch)) * math.cos(math.radians(yaw)),
             c[1] - back * math.cos(math.radians(pitch)) * math.sin(math.radians(yaw)),
             c[2] - back * math.sin(math.radians(pitch))]
    link.request("overlay", on=False)
    ans = link.request("camera", pos=cam_a, yaw=yaw, pitch=pitch)
    aspect = ans.get("picture", {}).get("aspect") or 16 / 9
    time.sleep(0.3)
    shot("a1")
    time.sleep(0.3)
    shot("a2")
    link.request("camera", pos=cam_a, yaw=yaw + 90.0, pitch=pitch)
    time.sleep(0.3)
    shot("b")
    link.request("camera", pos=cam_a, yaw=yaw, pitch=pitch)
    sel = link.request("select", ids=ids)
    link.request("overlay", on=True)
    time.sleep(0.3)
    ev = shot("o")
    ov = link.request("overlay")
    link.request("overlay", on=False)
    time.sleep(0.3)
    shot("a3")
    link.request("quit")
    link.close()
    p.wait()

    bad = 0
    same_a = np.array_equal(shots["a1"], shots["a2"]) and np.array_equal(shots["a1"], shots["a3"])
    moved = int(np.count_nonzero(np.any(shots["a1"] != shots["b"], axis=2)))
    h, w = shots["a1"].shape[:2]
    bad += say(same_a and moved * 10 > w * h,
               f"arena_draw: held, the picture from the edit view: the same view three times the same picture "
               f"({same_a}), the view turned 90 degrees {moved * 100 // (w * h)}% of the pixels other")
    lines = ov.get("lines", [])
    # (the overlay's pixels: within its lines' half width and 2 pixels of each; the rest of the picture the same)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    mask = np.zeros((h, w), dtype=bool)
    for x0, y0, x1, y1, lw, _ in lines:
        lo_x, hi_x = int(max(0, min(x0, x1) - lw - 3)), int(min(w, max(x0, x1) + lw + 4))
        lo_y, hi_y = int(max(0, min(y0, y1) - lw - 3)), int(min(h, max(y0, y1) + lw + 4))
        if lo_x >= hi_x or lo_y >= hi_y:
            continue
        px, py = xx[lo_y:hi_y, lo_x:hi_x] + 0.5, yy[lo_y:hi_y, lo_x:hi_x] + 0.5
        dx, dy = x1 - x0, y1 - y0
        L = dx * dx + dy * dy
        t = np.clip(((px - x0) * dx + (py - y0) * dy) / L, 0, 1) if L > 0 else 0
        dd = np.hypot(px - (x0 + t * dx), py - (y0 + t * dy))
        mask[lo_y:hi_y, lo_x:hi_x] |= dd <= lw / 2 + 2.0
    diff = np.any(shots["a1"] != shots["o"], axis=2)
    outside = int(np.count_nonzero(diff & ~mask))
    inside = int(np.count_nonzero(diff & mask))
    covered = inside / max(1, int(np.count_nonzero(mask)))
    bad += say(ev.get("overlay") is True and lines and outside == 0 and covered > 0.3,
               f"arena_draw: the overlay ({len(lines)} lines, {len(sel.get('selected', []))} selected {sel.get('selected')}): "
               f"{inside} pixels other on its lines ({covered:.0%} of them), {outside} other off them")
    # (the gizmo where this check's view puts the selected moby: its arrows start at its place)
    pt = edit_link.view_point(cam_a, yaw, pitch, 60.0, aspect, moby["pos"])
    want = None if pt is None else ((pt[0] * 0.5 + 0.5) * w, (0.5 - pt[1] * 0.5) * h)
    ends = [(l[0], l[1]) for l in lines] + [(l[2], l[3]) for l in lines]
    off = min((math.hypot(x - want[0], y - want[1]) for x, y in ends), default=1e9) if want else 1e9
    bad += say(off <= 2.0, f"arena_draw: the gizmo of {moby['id']} at {off:.2f} pixels from where this check's own view "
               f"(60 degrees, aspect {aspect:.4f}) puts it")
    if bad:
        print(f"NOTE  arena_draw: the screenshots in {out}", flush=True)
    return bad


def level_offset(path):
    """level.txt's `offset x y z` (added to every coordinate by the composer), else 0 0 0."""
    for line in open(path, encoding="utf-8"):
        w = line.split("#", 1)[0].split()
        if len(w) == 4 and w[0] == "offset":
            return tuple(float(v) for v in w[1:])
    return (0.0, 0.0, 0.0)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("layer", choices=("static", "tours", "editor", "levels", "parity", "editmode", "wasm"))
    ap.add_argument("--game", required=True)
    ap.add_argument("--plugin")
    ap.add_argument("--assets")
    ap.add_argument("--mods")
    ap.add_argument("--baseline")
    ap.add_argument("--out", required=True)
    ap.add_argument("--lock")
    ap.add_argument("--memory")
    ap.add_argument("--only", help="editor: only these Veldin legs; levels: these levels; parity: these runs "
                                   "(comma-separated), the rest skipped")
    ap.add_argument("--reference-game", help="parity: the same game source built with the engine it pins")
    ap.add_argument("--reference-assets", help="parity: that build's assets")
    ap.add_argument("--engine-arena", help="parity: the engine's game gets the Arena built from this plugin source (the "
                                           "ABI 20 one) instead of the reference's library")
    ap.add_argument("--keep", action="store_true", help="wasm: keep the traces that are the same")
    ap.add_argument("--setup-mods-dir", action="store_true",
                    help="editor: the game has tests/build/rac1/setup-mods-dir.patch: check its setup honours RAC1_MODS_DIR")
    a = ap.parse_args()
    a.game = os.path.abspath(a.game)
    if a.layer == "static":
        if not a.plugin:
            ap.error("static needs --plugin")
        bad = static(a)
    elif a.layer == "editmode":
        if not (a.assets and a.mods):
            ap.error("editmode needs --assets and --mods")
        bad = editmode(a)
    elif a.layer == "wasm":
        if not (a.assets and a.mods and a.engine_arena):
            ap.error("wasm needs --assets, --mods and --engine-arena")
        bad = wasm(a)
    elif a.layer == "parity":
        if not (a.assets and a.mods and a.reference_game and a.reference_assets):
            ap.error("parity needs --assets, --mods, --reference-game and --reference-assets")
        bad = parity(a)
    else:
        if not (a.assets and a.mods and a.baseline):
            ap.error(f"{a.layer} needs --assets, --mods and --baseline")
        bad = tours(a) if a.layer == "tours" else levels(a) if a.layer == "levels" else editor(a)
    print(f"arena_acceptance {a.layer}: " + ("all checks passed" if bad == 0 else f"{bad} checks failed"))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
