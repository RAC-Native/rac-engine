#!/usr/bin/env python3
"""The look's layers in RAC1's own picture (docs/editor.md, "The look", K2 and K3; tests/build/rac1's m15 and m16).

    python3 tools/checks/look_check.py --game <rac1 checkout, built> --assets <its assets> --out <dir> [--level 1]
        [--legs mod,edit] [--prefix "<command before each run>"]

mod     a mod that moves one lamp and changes one material (look/levelNN.txt), Graphics: Enhanced: the pictures differ from
        the game's, and are the ones of the game's own file with the same two lines changed; Graphics: Original: no
        difference. One frame only runs the same in all of them.
edit    the edit mode: `look` lists the file's entries; `look_layer` changes the held picture, null gives it back; `look_at`
        names the surface under a point; what is saved reads back the same; with Graphics: Original `look_layer` is refused.

Headless, one run at a time (--prefix: a lock, a memory limit)."""
import argparse
import os
import shlex
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "editor"))
import edit_link  # noqa: E402
from look_model import Entry, LookModel  # noqa: E402

BAD = 0
SHOTS = (400, 500)


def say(good, text):
    global BAD
    BAD += not good
    print(("ok    " if good else "FAIL  ") + text, flush=True)
    return good


def read(path):
    with open(path, "rb") as f:
        return f.read()


def differ(a, b):
    """How many of two PPMs' pixels differ (-1: not the same size)."""
    if a == b:
        return 0
    if len(a) != len(b):
        return -1
    return sum(1 for i in range(0, len(a), 3) if a[i:i + 3] != b[i:i + 3])


class Run:
    def __init__(self, a, name, enhanced, more):
        self.dir = os.path.join(a.out, name)
        shutil.rmtree(self.dir, ignore_errors=True)
        os.makedirs(self.dir)
        for x in ("data", "shaders"):
            if os.path.exists(os.path.join(a.game, x)):
                os.symlink(os.path.join(a.game, x), os.path.join(self.dir, x))
        self.log = os.path.join(self.dir, "run.log")
        open(os.path.join(self.dir, "graphics.txt"), "w").close()
        self.env = dict(os.environ, RAC1_HEADLESS="1", RAC1_NO_MOVIES="1", RAC1_ASSETS=a.assets, RAC1_GOTO="%d@80" % a.level,
                        RAC1_GRAPHICS_FILE=os.path.join(self.dir, "graphics.txt"), RAC1_SHADOWS="1" if enhanced else "0", RAC1_MODS="0")
        if enhanced:
            self.env.update(RAC1_SURFACE_DETAIL="2", RAC1_PARTICLES="0")
        self.env.update(more)
        self.cmd = shlex.split(a.prefix) + [os.path.join(a.game, "build", "rac1-native")]

    def pictures(self):
        self.env.update(RAC1_FRAMES=str(SHOTS[-1] + 10), RAC1_SHOTS=",".join(map(str, SHOTS)))
        with open(self.log, "wb") as f:
            code = subprocess.run(self.cmd, cwd=self.dir, env=self.env, stdout=f, stderr=subprocess.STDOUT).returncode
        got = [os.path.join(self.dir, "shot_%d.ppm" % n) for n in SHOTS]
        if code != 0 or not all(map(os.path.exists, got)):
            say(False, "%s: the run ended %d, see %s" % (os.path.basename(self.dir), code, self.log))
            sys.exit(1)
        return [read(p) for p in got]


def changed_lines(text, hero):
    """The file's text with its lamp nearest to `hero` moved and its first metals made glowing, and the layer that says only that."""
    lines = text.splitlines(keepends=True)
    layer, done = [], set()
    lamps = [(sum((v - h) ** 2 for v, h in zip([Entry(t).values[k] for k in "xyz"], hero)), n) for n, t in enumerate(lines) if t.startswith("light ")]
    for n, t in enumerate(lines):
        e = Entry(t) if t.strip() and not t.startswith("#") else None
        if e is None:
            continue
        end = t[len(t.rstrip("\r\n")):]
        if lamps and n == min(lamps)[1]:
            was = e.place()
            e.values.update(x=hero[0], y=hero[1], z=hero[2] + 2.0, r=1.0, g=0.1, b=0.1, intensity=3.0, radius=12.0)
            lines[n] = e.text() + end
            layer.append(e.text() + " was " + " ".join(was) + "\n")
            done.add("light")
        elif e.word == "material" and e.type == "metal" and "material" not in done:
            e.values.update(glow=3.0, glow_threshold=0.0)
            lines[n] = e.text() + end
            layer.append(e.text() + "\n")
            done.add("material")
    return "".join(lines), "".join(layer), done


def the_hero(a):
    """Where the hero stands on the level, from the edit mode."""
    run = Run(a, "hero", True, {})
    link, proc = open_edit(a, run)
    pos = next(e for e in link.request("entities")["entities"] if e["kind"] == "hero")["pos"]
    link.request("quit")
    proc.wait(60)
    return pos


def open_edit(a, run):
    run.env["RAC1_FRAMES"] = "30000"
    with open(run.log, "wb") as f:
        proc = subprocess.Popen(run.cmd + ["--edit", "0"], cwd=run.dir, env=run.env, stdout=f, stderr=subprocess.STDOUT)
    link = edit_link.GameLink(edit_link.port_from_log(run.log))
    link.request("play", until="level", id=a.level)
    wait(link, "paused", lambda ev: ev["frame"] > 80)
    link.request("step", n=120)  # (the level's entry settled)
    wait(link, "paused")
    return link, proc


def wait(link, event, good=lambda ev: True, seconds=600):
    t0 = time.time()
    while time.time() - t0 < seconds:
        for ev in link.poll():
            if ev["event"] == event and good(ev):
                return ev
        time.sleep(0.02)
    raise TimeoutError("no %s event" % event)


def leg_mod(a, hero):
    name = "level%02d.txt" % a.level
    data = os.path.join(a.game, "data", "lights")
    with open(os.path.join(data, name), encoding="utf-8", newline="") as f:
        whole, layer, done = changed_lines(f.read(), hero)
    say(done == {"light", "material"}, "a lamp and a material to change on level %d" % a.level)
    lights = os.path.join(a.out, "lights")
    shutil.rmtree(lights, ignore_errors=True)
    shutil.copytree(data, lights)
    with open(os.path.join(lights, name), "w", encoding="utf-8", newline="") as f:
        f.write(whole)
    mods = os.path.join(a.out, "mods")
    shutil.rmtree(mods, ignore_errors=True)
    os.makedirs(os.path.join(mods, "look-check", "look"))
    with open(os.path.join(mods, "look-check", "mod.json"), "w") as f:
        f.write('{"name": "Look check", "author": "the checks", "version": "1", "description": ""}\n')
    with open(os.path.join(mods, "look-check", "look", name), "w") as f:
        f.write(layer)
    with_mod = dict(RAC1_MODS="1", RAC1_MODS_DIR=mods)
    for enhanced in (True, False):
        how = "Enhanced" if enhanced else "Original"
        plain = Run(a, "plain-" + how, enhanced, {}).pictures()
        r = Run(a, "mod-" + how, enhanced, with_mod)
        mod = r.pictures()
        if not enhanced:
            say(mod == plain, "Graphics: Original: the mod changes nothing")
            continue
        own = Run(a, "file-" + how, enhanced, dict(RAC1_LIGHTS_DIR=lights)).pictures()
        n = [differ(x, y) for x, y in zip(plain, mod)]
        say(all(v > 0 for v in n), "the mod's lamp and material are seen: %s pixels differ" % n)
        say(mod == own, "the same pictures as the game's own file changed the same way: %s pixels differ" % [differ(x, y) for x, y in zip(own, mod)])
        say(b"look-check's layer" in read(r.log), "the log names the layer")
        say(b"nothing to remove" not in read(r.log) and b"is not there" not in read(r.log), "the lamp it replaces was found")


def leg_edit(a, hero):
    mods = os.path.join(a.out, "edit-mods")
    shutil.rmtree(mods, ignore_errors=True)
    os.makedirs(os.path.join(mods, "look-check"))
    with open(os.path.join(mods, "look-check", "mod.json"), "w") as f:
        f.write('{"name": "Look check", "author": "the checks", "version": "1", "description": ""}\n')
    env = dict(RAC1_MODS="1", RAC1_MODS_DIR=mods)
    run = Run(a, "edit", True, env)
    link, proc = open_edit(a, run)

    def shot(name):
        for k in range(2):  # (the second: every pass drawn with the look as it is now)
            path = os.path.join(run.dir, "%s%d.ppm" % (name, k))
            link.request("shot", file=path)
            wait(link, "shot")
        return read(path)
    link.request("camera", pos=[hero[0] - 8, hero[1], hero[2] + 5], yaw=0.0, pitch=-25.0)
    m = LookModel(link.request)
    m.refresh()
    with open(os.path.join(a.game, "data", "lights", "level%02d.txt" % a.level), encoding="utf-8") as f:
        lines = [t for t in f if t.strip() and not t.startswith("#")]
    own = [r for r in m.rows() if r.file == "level"]
    say(m.enhanced and 0 < len(own) <= len(lines), "look: %d entries of the level's %d lines, %d of every level's" % (len(own), len(lines), len(m.rows()) - len(own)))
    m.target = "look-check"
    still = [shot("still"), shot("again")]
    say(still[0] == still[1], "the held picture is still: %d pixels differ" % differ(*still))
    m.add("light %.3f %.3f %.3f 1 0.1 0.1 4 14 0 1" % (hero[0], hero[1], hero[2] + 2.0))
    lit = shot("lit")
    say(differ(still[0], lit) > 0, "a light added is seen: %d pixels differ" % differ(still[0], lit))
    m.undo()
    back = shot("back")
    say(back == still[0], "undone, the picture is back: %d pixels differ" % differ(still[0], back))
    m.redo()
    say(not os.path.exists(os.path.join(mods, "look-check", "look")), "nothing written before Save")
    saved = m.save()
    after = shot("saved")
    say(len(saved) == 1 and after == lit, "saved, the picture stays: %s" % saved)
    link.request("look_at", x=0.0, y=-0.3)
    at = wait(link, "look_at")
    say(at["point"] is not None and at.get("surface"), "look_at: %s" % {k: at.get(k) for k in ("point", "surface")})
    if at.get("surface"):
        s = at["surface"]
        m.add("emissive %s %d tex %d 4 0" % (s["kind"], s["class"], s["tex"]))
        n = differ(lit, shot("tagged"))
        say(n > 0, "the surface under the point tagged: %d pixels differ" % n)
    r = link.request("look_layer", file="level", mod="nobody", text="")
    say(not r["ok"], "a mod that is not on: refused (%s)" % r.get("error"))
    link.request("quit")
    say(proc.wait(60) == 0, "the game ends")
    run = Run(a, "edit-original", False, env)
    link, proc = open_edit(a, run)
    r = link.request("look_layer", file="level", mod="look-check", text="sun 0 10\n")
    say(not r["ok"] and link.request("look")["enhanced"] is False, "Graphics: Original: refused (%s)" % r.get("error"))
    link.request("quit")
    proc.wait(60)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--game", required=True, type=os.path.abspath)
    p.add_argument("--assets", required=True, type=os.path.abspath)
    p.add_argument("--out", required=True, type=os.path.abspath)
    p.add_argument("--level", type=int, default=1)
    p.add_argument("--legs", default="mod,edit")
    p.add_argument("--prefix", default="")
    a = p.parse_args()
    os.makedirs(a.out, exist_ok=True)
    hero = the_hero(a)
    print("the hero at", hero, flush=True)
    for leg in a.legs.split(","):
        {"mod": leg_mod, "edit": leg_edit}[leg](a, hero)
    print("look_check: %s" % ("all checks passed" if BAD == 0 else "%d failed" % BAD))
    return BAD != 0


if __name__ == "__main__":
    sys.exit(main())
