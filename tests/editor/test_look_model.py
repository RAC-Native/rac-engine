#!/usr/bin/env python3
"""tests/editor: tools/editor/look_model.py (docs/editor.md, "The look", K3) against the engine's own merge.

    python3 tests/editor/test_look_model.py <tests/look's look_dump> [<rac1's data/lights>]

A stand-in game answers `look` and `look_layer` through look_dump (rac::look). On files written here, and on each of the
game's levels when given: every edit made in a mod's layer, and in the game's own file, changes the entry it was made on and
nothing else; undone, the picture's entries are what they were; the game's files are not touched by a mod's edit; saved and
read again, the same entries.
"""
import os
import random
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "editor"))
from look_model import Entry, LookModel  # noqa: E402

LEVEL = """# a level
light 1 2 3  1 1 1  1 8 0 1
light 4 5 6  1 0.5 1  2 8 0.5 1 id gate
emit tie 5 0 0 1  1 1 1  1 8
emit tie 5 0 0 2  1 1 1  1 8 0 0.5 aim 0 0 1 40
emissive tie 5 tex 1 2 0.25
material tie 5 tex 1 metal 0.5 1
material tfrag 0 tex 7 puddle
emissive tfrag 0 tex 8
sun 10 20
sun_rays off
particles embers 1 box 0 0 0 1 1 1
particles embers 2 box 5 5 5 6 6 6
particles dust 1
interior 0 0 0 5 5 5
noauto 77
rain on
"""
CLASSES = """emit moby 805 0 0 1  1 1 0  1 4 0 0 joint 3
emissive moby 805 tex 1 2
material moby 806 tex 0 metal 0.3 1
material moby 999 tex 0 metal 0.3 1
"""
OTHER = """light 1 2 9  1 1 1  1 8 0 1 was 1 2 3
material tie 5 tex 2 wet
remove noauto 77
"""
DUMP = sys.argv[1]
fail = checks = 0


def check(cond, what):
    global fail, checks
    checks += 1
    if not cond:
        fail += 1
        if fail < 20:
            print("FAIL", what)


class Game:
    """The requests of the edit mode, over files in `top`: mods in the game's order, the first winning."""

    def __init__(self, top, level, classes, mods, on):
        self.top, self.on = top, on
        self.mods = list(mods)
        self.base = {"level": os.path.join(top, "base", "level00.txt"), "classes": os.path.join(top, "base", "classes.txt")}
        os.makedirs(os.path.join(top, "base"))
        for k, t in (("level", level), ("classes", classes)):
            with open(self.base[k], "w", newline="") as f:
                f.write(t)
        for m, t in mods.items():
            if t:
                os.makedirs(os.path.join(top, m, "look"))
                with open(self.path("level", m), "w") as f:
                    f.write(t)
        self.texts = {}

    def path(self, file, mod):
        return os.path.join(self.top, mod, "look", os.path.basename(self.base[file])) if mod else self.base[file]

    def request(self, cmd, **q):
        if cmd == "look_layer":
            if q["mod"] and q["mod"] not in self.mods:
                return {"ok": False, "error": "no such layer"}
            self.texts[(q["file"], q["mod"])] = q["text"]
            if q["text"] is None:
                del self.texts[(q["file"], q["mod"])]
            return {"ok": True, "path": self.path(q["file"], q["mod"])}
        args = [DUMP, ",".join(map(str, self.on))]
        for file in ("level", "classes"):
            for mod in [""] + self.mods[::-1]:
                p = self.path(file, mod)
                if (file, mod) in self.texts:
                    p = os.path.join(self.top, "text")
                    p += file + mod
                    with open(p, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
                        f.write(self.texts[(file, mod)])
                elif mod and not os.path.exists(p):
                    continue
                args.append(mod + "=" + p)
            if file == "level":
                args.append("--")
        r = {"ok": True, "layers": [], "entries": [], "notes": [], "mods": self.mods, "enhanced": True}
        for line in subprocess.run(args, capture_output=True, check=True).stdout.decode("utf-8", "surrogateescape").split("\n"):
            t = line.split("\t")
            if t[0] == "L":
                r["layers"].append({"file": t[1], "mod": t[2], "exists": t[3] == "1"})
            elif t[0] == "E":
                e = {"file": t[1], "mod": t[2], "line": int(t[3]), "live": t[4] == "1", "overridden": t[5] == "1", "text": t[7], "value": t[8]}
                if t[6] != "-1":
                    e["into"] = int(t[6])
                r["entries"].append(e)
            elif t[0] == "N":
                r["notes"].append(t[1])
        return r


def canon(row_or_text):
    """An entry's values, without what names it across the layers."""
    e = Entry(row_or_text if isinstance(row_or_text, str) else row_or_text.value)
    e.without("was", 3)
    e.without("id", 1)
    return e.text()


def picture(m):
    return sorted(canon(r) for r in m.rows() if not r.value.startswith("remove"))


def changed(m, before):
    now, gone = picture(m), list(before)
    for v in list(now):
        if v in gone:
            gone.remove(v)
            now.remove(v)
    return gone, now


def edited(row, rnd):
    e = Entry(row.value)
    names = [f for f in e.schema() if f[0] not in ("on", "glow_threshold")]
    if not names:
        return None
    name, _, lo, hi = rnd.choice(names)
    v = e.values[name] + 1.5 if lo is None else lo + (hi - lo) * rnd.choice([0.25, 0.5, 0.75])
    return {name: round(v, 2)} if abs(v - e.values[name]) > 0.02 else None


def run(level, classes, mods, on, target, rnd, every, what):
    top = tempfile.mkdtemp()
    try:
        game = Game(top, level, classes, mods, on)
        m = LookModel(game.request)
        m.refresh()
        m.target = target
        start = picture(m)
        rows = [r for r in m.rows() if not r.value.startswith("remove")]
        for row in rows if every else rnd.sample(rows, min(len(rows), 12)):
            for how in ("set", "remove", "twice"):
                values = edited(row, rnd)
                if how != "remove" and values is None:
                    continue
                name = "%s: %s %s %s" % (what, how, row.value, values)
                want = Entry(row.value)
                want.values.update(values or {})
                try:
                    m.remove(row) if how == "remove" else m.set(row, values)
                except ValueError as err:
                    check(target == "" and row.mod != "", name + ": " + str(err))
                    break
                gone, new = changed(m, start)
                if how == "remove":
                    check(gone == [canon(row)] and new == [], name + " gave %s %s" % (gone, new))
                else:
                    check(gone == [canon(row)] and new == [canon(want.text())], name + " gave %s %s" % (gone, new))
                check(not m.notes, name + " notes %s" % m.notes)
                if how == "twice":  # (the entry, the target's now, edited again and then removed there: gone, not the old one back)
                    mine = next((r for r in m.rows() if canon(r) == canon(want.text())), None)
                    if mine is None:
                        continue
                    check(mine.mod == target, name + ": whose it is")
                    m.remove(mine)
                    check(changed(m, start) == ([canon(row)], []), name + ", removed: %s %s" % changed(m, start))
                    m.undo()
                m.undo()
                check(picture(m) == start, name + ", undone")
                check(not m.texts, name + ", nothing left")
        # something new, then everything saved
        m.add("light 5050 50 50 1 0 0 2 6 0 1")
        m.add("light 5051 50 50 1 0 0 2 6 0 1")
        m.add("material tfrag 0 tex 9999 lava")
        ids = [Entry(r.value).option("id", 1) for r in m.rows() if r.value.startswith(("light 505",))]
        check(len(ids) == 2 and ids[0] != ids[1], what + ": ids %s" % ids)
        row = rows[0]
        if edited(row, rnd) and not (target == "" and row.mod):
            m.set(row, edited(row, rnd))
        now = picture(m)
        m.save()
        check(not game.texts and picture(m) == now and len(now) == len(start) + 3, what + ": saved")
        if target:
            for k, t in (("level", level), ("classes", classes)):
                with open(game.base[k], newline="") as f:
                    check(f.read() == t, what + ": the game's file touched")
    finally:
        shutil.rmtree(top)


rnd = random.Random(13)
for target in ("mine", ""):
    for mods in ({"mine": ""}, {"mine": "", "other": OTHER}, {"other": OTHER, "mine": ""}):
        if target == "mine" and list(mods)[0] == "other":
            continue
        run(LEVEL, CLASSES, mods, [805, 806], target, rnd, True, "%s over %s" % (target or "the game's", list(mods)))
        run(LEVEL.replace("\n", "\r\n"), CLASSES, mods, [805, 806], target, rnd, False, "CRLF")
# a mod the other one wins over: refused where the other has the last word, done elsewhere
top = tempfile.mkdtemp()
m = LookModel(Game(top, LEVEL, CLASSES, {"other": OTHER, "mine": ""}, [805]).request)
m.refresh()
m.target = "mine"
by = {canon(r): r for r in m.rows()}
try:
    m.set(next(r for r in m.rows() if r.mod == "other" and r.value.startswith("light")), {"radius": 3})
    check(False, "an entry of a stronger mod edited")
except ValueError:
    check(True, "")
m.set(next(r for r in m.rows() if "gate" in r.value), {"radius": 3})
check(any(r.mod == "mine" and r.entry.values["radius"] == 3 for r in m.rows() if r.entry.word == "light"), "a weaker mod's own edit")
shutil.rmtree(top)
if len(sys.argv) > 2:
    data = sys.argv[2]
    with open(os.path.join(data, "classes.txt"), newline="") as f:
        classes = f.read()
    for n in range(19):
        with open(os.path.join(data, "level%02d.txt" % n), newline="") as f:
            level = f.read()
        run(level, classes, {"mine": ""}, [500, 501, 1440], "mine", rnd, False, "level %d" % n)
        run(level, classes, {"mine": ""}, [500, 501, 1440], "", rnd, False, "level %d's own file" % n)
print("look_model: %d checks, %d failed" % (checks, fail))
sys.exit(1 if fail else 0)
