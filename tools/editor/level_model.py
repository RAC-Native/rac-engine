#!/usr/bin/env python3
"""tools/editor/level_model.py - the editor's model of a level: its entities on top of the structured level source
(tools/cook/level_source.py; docs/modding.md, section 7, step M5).

An entity is a line that places something: an object, a checkpoint, a trigger box, a rail, a path, where the hero starts.
The model finds them, reads and writes their positions and their other arguments, adds and removes lines, and saves.
Every edit changes only its own line: a level saved with no edit is byte for byte the file it was read from, and an edited
one differs on the edited lines only (the tests check both on Daino's Arena). Windows' line ends (CRLF, a level.txt saved by
Notepad) are read and kept, a new line gets the file's.

What a line means is read from a schema (POSITIONS below: rac1's level.txt, rac1-native-game docs/mods.md "Level mods").
A game whose level source has other kinds adds its own; a kind the schema does not know is still listed, without a
position, and edited as text. Numbers keep their spelling unless edited; an edited number is written in its shortest
form (fmt_num).

    python3 tools/editor/level_model.py list <level.txt>                       the entities, one a line
    python3 tools/editor/level_model.py move <level.txt> <id> <x> <y> <z> [out]  an entity moved (written to out, or in place)
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cook"))
import level_source  # noqa: E402

# kind -> where its position is: ("at", i) the three arguments from i; ("named_at", i) the same, args[0] its name;
# ("box", i) two corners from i; ("points", first) a list of points from the first number at or after `first`
POSITIONS = {
    "moby": ("at", 1),        # moby <class> x y z [yaw] [slot=value ...]
    "object": ("at", 1),      # object <class> x y z [yaw] [key=value ...]
    "hero": ("at", 0),        # hero x y z [yaw]  (hero auto / generic / <planet> ...: no position)
    "ship": ("at", 0),        # ship x y z yaw    (ship none)
    "checkpoint": ("named_at", 1),  # checkpoint <name> x y z [yaw]
    "entry": ("named_at", 1),       # entry <name> x y z yaw
    "trigger": ("box", 1),          # trigger <name> x0 y0 z0 x1 y1 z1
    "rail": ("points", 1),          # rail <name> [loop] [mesh [<material>]] [nostrip] x y z x y z ...
    "path": ("points", 1),          # path <name> x y z [x y z ...]
}


def is_num(s):
    try:
        float(s)
        return True
    except ValueError:
        return False


def fmt_num(v):
    """The shortest text that reads back as the same float32-ish value at 4 decimals: 12 -> '12', 0.5 -> '0.5'."""
    t = ("%.4f" % v).rstrip("0").rstrip(".")
    return "0" if t in ("-0", "") else t


class Entity:
    def __init__(self, eid, entry, section):
        self.id = eid            # 1, 2, ... in the file's order
        self.entry = entry       # the level source's entry (edited in place)
        self.section = section   # the section's name, or None for the level's main part

    @property
    def kind(self):
        return self.entry["key"]

    @property
    def args(self):
        return self.entry["args"]

    def _layout(self):
        spec = POSITIONS.get(self.kind)
        if spec is None:
            return None
        how, i = spec
        if how in ("at", "named_at"):
            if len(self.args) >= i + 3 and all(is_num(a) for a in self.args[i:i + 3]):
                return ("at", i)
            return None
        if how == "box":
            return ("box", i) if len(self.args) >= i + 6 and all(is_num(a) for a in self.args[i:i + 6]) else None
        j = i
        while j < len(self.args) and not is_num(self.args[j]):
            j += 1
        n = (len(self.args) - j) // 3
        return ("points", j) if n >= 1 and all(is_num(a) for a in self.args[j:j + 3 * n]) else None

    def name(self):
        if self.kind in ("moby", "object"):
            return self.args[0] if self.args else ""
        if POSITIONS.get(self.kind, ("", 0))[0] in ("named_at", "box", "points"):
            return self.args[0] if self.args else ""
        return ""

    def points(self):
        """The entity's points (x, y, z): one for an object, two corners for a box, the list for a rail; [] for none."""
        lay = self._layout()
        if lay is None:
            return []
        how, i = lay
        count = 1 if how == "at" else 2 if how == "box" else (len(self.args) - i) // 3
        return [tuple(float(self.args[i + 3 * k + c]) for c in range(3)) for k in range(count)]

    def position(self):
        pts = self.points()
        if not pts:
            return None
        return tuple(sum(p[c] for p in pts) / len(pts) for c in range(3))

    def move_by(self, dx, dy, dz):
        lay = self._layout()
        if lay is None:
            raise ValueError(f"entity {self.id} ({self.kind}) has no position to move")
        how, i = lay
        count = 1 if how == "at" else 2 if how == "box" else (len(self.args) - i) // 3
        for k in range(count):
            for c, d in enumerate((dx, dy, dz)):
                if d != 0:
                    at = i + 3 * k + c
                    self.args[at] = fmt_num(float(self.args[at]) + d)

    def move_to(self, x, y, z):
        p = self.position()
        if p is None:
            raise ValueError(f"entity {self.id} ({self.kind}) has no position to move")
        self.move_by(x - p[0], y - p[1], z - p[2])

    def text(self):
        return " ".join([self.kind] + list(self.args))

    def set_text(self, line):
        words = line.split()
        if not words:
            raise ValueError("an empty line")
        self.entry["key"], self.entry["args"] = words[0], words[1:]


class LevelModel:
    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            self.original = f.read()
        self.doc = level_source.parse(self.original.decode("utf-8"))

    def entities(self, all_lines=False):
        """The lines that place something (all_lines: every line with a key), in the file's order."""
        out = []

        def walk(entries, section):
            for e in entries:
                if "key" not in e:
                    continue
                ent = Entity(len(out) + 1, e, section)
                if all_lines or ent.points():
                    out.append(ent)
                if "body" in e:
                    walk(e["body"], " ".join(e["args"][:1]) or e["key"])

        walk(self.doc["entries"], None)
        for k, ent in enumerate(out):
            ent.id = k + 1
        return out

    def entity(self, eid):
        for e in self.entities():
            if e.id == eid:
                return e
        raise KeyError(f"no entity {eid}")

    def _list_of(self, section):
        if section is None:
            return self.doc["entries"]
        for e in self.doc["entries"]:
            if e.get("key") in level_source.BLOCKS and e["args"][:1] == [section]:
                return e["body"]
        raise KeyError(f"no section {section}")

    def add(self, line, section=None, after=None):
        """A new line (its text), at the end of the level's main part or of a section, or after an entity."""
        words = line.split()
        target = self._list_of(section) if after is None else None
        indent = "" if section is None else "  "
        new = {"key": words[0], "args": words[1:], "indent": indent}
        if after is not None:
            for lst in self._all_lists():
                for k, e in enumerate(lst):
                    if e is after.entry:
                        new["indent"] = e.get("indent", "")
                        lst.insert(k + 1, new)
                        return new
            raise KeyError("no such entity")
        target.append(new)
        return new

    def remove(self, ent):
        for lst in self._all_lists():
            for k, e in enumerate(lst):
                if e is ent.entry:
                    del lst[k]
                    return
        raise KeyError("no such entity")

    def _all_lists(self):
        lists = [self.doc["entries"]]
        for e in self.doc["entries"]:
            if "body" in e:
                lists.append(e["body"])
        return lists

    def text(self):
        return level_source.write(self.doc)

    def changed(self):
        return self.text().encode("utf-8") != self.original

    def save(self, path=None):
        data = self.text().encode("utf-8")
        with open(path or self.path, "wb") as f:
            f.write(data)
        if path is None or os.path.abspath(path) == os.path.abspath(self.path):
            self.original = data


def open_model(path):
    """The model for a level's source: a RAC3 gameplay source (JSON, tools/cook/rac3_gameplay.py) or a level.txt."""
    with open(path, "rb") as f:
        head = f.read(256)
    if head.lstrip().startswith(b"{") and b'"rac-gameplay-source"' in head:
        import gameplay_model  # noqa: E402 (beside this file)
        return gameplay_model.GameplayModel(path)
    return LevelModel(path)


def main(argv):
    if len(argv) >= 3 and argv[1] == "list":
        m = LevelModel(argv[2])
        for e in m.entities():
            p = e.position()
            where = f"({p[0]:.2f}, {p[1]:.2f}, {p[2]:.2f})"
            print(f"{e.id:4} {e.kind:10} {e.name():24} {where:28} {e.section or ''}")
        return 0
    if len(argv) >= 7 and argv[1] == "move":
        m = LevelModel(argv[2])
        m.entity(int(argv[3])).move_to(float(argv[4]), float(argv[5]), float(argv[6]))
        m.save(argv[7] if len(argv) > 7 else None)
        return 0
    print(__doc__.strip().split("\n\n")[-1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
