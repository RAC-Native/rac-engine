"""tools/editor/look_model.py - a level's look (its lights, materials, sky and particles: docs/editor.md, "The look"), edited
as lines of one layer: a mod's look/levelNN.txt and look/classes.txt, or the game's own files. No window here.

The game merges the layers (the engine's rac::look) and says what each line became (`look`); this writes lines. An edit is a
change of the chosen layer's text, sent to the game (`look_layer`: in its memory only) and, on save(), written to the file.

    m = LookModel(request)               request(cmd, **fields) -> the game's answer (edit_link.GameLink.request)
    m.refresh()                          the layers and the entries as the game has them now
    m.target = "my-mod"                  the layer edited: a mod on in this run; "" the game's own files
    m.rows()                             the entries in the picture: [Row]
    m.set(row, values) / m.remove(row) / m.add(line, file="level")     ValueError says why not
    m.undo() / m.redo() / m.save() / m.dirty() / m.resend()
"""
import os
import re

# a word's numbers, in their order: (name, default, low, high); rac::look's ranges where it has them
LIGHT = [("x", 0, None, None), ("y", 0, None, None), ("z", 0, None, None), ("r", 1, 0, 1), ("g", 0.8, 0, 1), ("b", 0.55, 0, 1),
         ("intensity", 1, 0, 8), ("radius", 8, 0.1, 60), ("flicker", 0, 0, 1)]
MATERIALS = {
    "metal": [("roughness", 0.35, 0.03, 1), ("strength", 1, 0, 2)],
    "wet": [("wetness", 0.6, 0, 1), ("roughness", 0.45, 0.05, 1)],
    "puddle": [("coverage", 0.4, 0, 1), ("scale", 0.3, 0.02, 4), ("wetness", 0.6, 0, 1)],
    "lava": [("strength", 1.3, 0, 4), ("pulse", 0.15, 0, 1), ("threshold", 0, 0, 1)],
    "water": [("strength", 1, 0, 2), ("ripples", 1, 0, 3)],
    "mud": [("wetness", 0.5, 0, 1), ("drift", 1, 0, 3)],
    "quicksand": [("drift", 1, 0, 3), ("gloss", 0.3, 0, 1)],
    "grass": [("height", 0.05, 0.01, 0.3), ("density", 18, 2, 40), ("bend", 0.6, 0, 2)],
}
GLOW = [("glow", 0, 0, 4), ("glow_threshold", 0, 0, 1)]
PLAIN = {
    "light": LIGHT + [("on", 1, 0, 1)],
    "emit": LIGHT + [("down", 0, 0, 1)],
    "emissive": [("strength", 1, 0, 4), ("threshold", 0, 0, 1)],
    "sun": [("azimuth", 0, -180, 360), ("elevation", 45, 0, 90)],
    "sky": [("r", 0.52, 0, 2), ("g", 0.58, 0, 2), ("b", 0.68, 0, 2)],
    "sun_rays_strength": [("strength", 1, 0, 2)],
}
KINDS = ("tfrag", "tie", "shrub", "moby", "surface")


def num(v):
    s = "%.3f" % float(v)
    s = s.rstrip("0").rstrip(".")
    return "0" if s in ("-0", "") else s


class Entry:
    """One line, taken apart: its word, its head ("tie 5 tex 1": what it is about), its numbers by name, its tail (the rest,
    as written)."""

    def __init__(self, text):
        t = text.split("#")[0].split()
        self.word = t[0] if t else ""
        self.head, self.values, self.tail, self.type = [], {}, [], None
        t = t[1:]
        if self.word == "emit":
            self.head, t = t[:2], t[2:]
        elif self.word in ("emissive", "material"):
            self.head, t = t[:4], t[4:]
            if self.word == "material":
                self.type, t = t[0], t[1:]
        elif self.word not in PLAIN:
            self.tail = t
            return
        schema = self.schema()
        n = 0
        while n < len(t) and _number(t[n]):
            n += 1
        own = [f for f in schema if f not in GLOW]
        for (name, default, _, _), v in zip(own, t[:n] + [None] * len(own)):
            self.values[name] = float(v) if v is not None else float(default)
        t = t[n:]
        if self.word == "material" and self.type != "lava":
            at = t.index("glow") if "glow" in t else None
            g = [float(v) for v in t[at + 1:at + 3] if _number(v)] if at is not None else []
            self.values["glow"], self.values["glow_threshold"] = (g + [0.0, 0.0])[:2]
            t = []
        self.tail = t

    def schema(self):
        if self.word == "material":
            return MATERIALS.get(self.type, []) + (GLOW if self.type != "lava" else [])
        return PLAIN.get(self.word, [])

    def option(self, name, count):
        """The tail's `name` and the words after it ("was": three), or None."""
        return self.tail[self.tail.index(name) + 1:][:count] if name in self.tail else None

    def without(self, name, count):
        if name in self.tail:
            at = self.tail.index(name)
            del self.tail[at:at + 1 + count]

    def key(self):
        """What this line replaces in the layers below, for the words that say it themselves; None: by `id` or `was`."""
        if self.word in ("light", "emit"):
            return None
        if self.word in ("emissive", "material"):
            return ("surface",) + tuple(self.head)
        if self.word == "particles":
            return (self.word, self.tail[0])
        if self.word in ("noauto", "interior_set", "interior"):
            return (self.word,) + tuple(num(v) for v in self.tail)
        return (self.word,)

    def place(self):
        return [num(self.values[k]) for k in ("x", "y", "z")]

    def text(self):
        out = [self.word] + self.head + ([self.type] if self.type else [])
        for name, *_ in self.schema():
            if name not in ("glow", "glow_threshold"):
                out.append(num(self.values[name]))
        if self.word == "material" and self.values.get("glow", 0) > 0:
            out += ["glow", num(self.values["glow"]), num(self.values["glow_threshold"])]
        return " ".join(out + self.tail)


def _number(s):
    return re.fullmatch(r"[-+]?(\d+\.?\d*|\.\d+)([eE][-+]?\d+)?", s) is not None


class Row:
    """An entry in the picture: the game's, with the line it is now."""

    def __init__(self, e):
        self.file, self.mod, self.line, self.raw = e["file"], e["mod"], e["line"], e["text"]
        self.value = e["value"]
        self.entry = Entry(self.value)

    def same_as(self, other):
        return (self.file, self.mod, self.line) == (other.file, other.mod, other.line)


class LookModel:
    def __init__(self, request):
        self.request = request
        self.target = ""
        self.layers, self.entries, self.notes, self.mods = [], [], [], []
        self.enhanced = False
        self.texts = {}   # (file, mod) -> the layer's text with the edits not saved
        self.states, self.at = [{}], 0

    def _ask(self, cmd, **fields):
        r = self.request(cmd, **fields)
        if not r.get("ok"):
            raise ValueError(r.get("error", cmd + " refused"))
        return r

    def refresh(self):
        r = self._ask("look")
        self.layers, self.entries, self.notes = r["layers"], r["entries"], r["notes"]
        self.mods, self.enhanced = r["mods"], r["enhanced"]

    def rows(self):
        return [Row(e) for e in self.entries if e["live"]]

    # ---- the layer's text ----
    def _path(self, file, mod):
        # (asked with the text it has: nothing changes; the game names a layer that has no file yet too)
        return self._ask("look_layer", file=file, mod=mod, text=self.texts.get((file, mod)))["path"]

    def text(self, file):
        if (file, self.target) in self.texts:
            return self.texts[(file, self.target)]
        path = self._path(file, self.target)
        if not os.path.exists(path):
            return ""
        with open(path, encoding="utf-8", errors="surrogateescape", newline="") as f:
            return f.read()

    def _put(self, changes):
        """The target's texts ({file: text}) made a step, and shown."""
        new = dict(self.texts)
        for file, text in changes.items():
            new[(file, self.target)] = text
        self._show(new)
        del self.states[self.at + 1:]
        self.states.append(new)
        self.at += 1

    def _show(self, new):
        for key in sorted(set(self.texts) | set(new)):
            if self.texts.get(key) != new.get(key):
                self._ask("look_layer", file=key[0], mod=key[1], text=new.get(key))
        self.texts = dict(new)
        self.refresh()

    def _go(self, to):
        if not 0 <= to < len(self.states):
            return False
        self._show(self.states[to])
        self.at = to
        return True

    def undo(self):
        return self._go(self.at - 1)

    def redo(self):
        return self._go(self.at + 1)

    def resend(self):
        """The edits not saved, given again to a game that loaded the level again."""
        for (file, mod), text in self.texts.items():
            self._ask("look_layer", file=file, mod=mod, text=text)
        self.refresh()

    def dirty(self):
        return bool(self.texts)

    def save(self):
        """The texts written to their files; the files written."""
        out = []
        for (file, mod), text in sorted(self.texts.items()):
            path = self._path(file, mod)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path + ".new", "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
                f.write(text)
            os.replace(path + ".new", path)
            out.append(path)
        for file, mod in list(self.texts):
            self._ask("look_layer", file=file, mod=mod, text=None)
        self.texts, self.states, self.at = {}, [{}], 0
        self.refresh()
        return out

    # ---- the edits ----
    def _order(self, file, mod):
        names = [""] + [la["mod"] for la in self.layers if la["file"] == file and la["mod"]]
        return names.index(mod) if mod in names else self._would_be(names, mod)

    def _would_be(self, names, mod):
        # (a layer not there yet: after every one whose mod comes later in the game's order, its first winning)
        return sum(1 for n in names if n == "" or self.mods.index(n) > self.mods.index(mod)) - 0.5

    def _check(self, row):
        if row.mod != self.target and self._order(row.file, row.mod) > self._order(row.file, self.target):
            raise ValueError("%s has the last word on this one: edit its layer, or lower its priority" % row.mod)

    @staticmethod
    def _lines(text):
        return text.splitlines(keepends=True) if text else []

    @staticmethod
    def _append(lines, new):
        eol = "\r\n" if lines and lines[0].endswith("\r\n") else "\n"
        if lines and not lines[-1].endswith("\n"):
            lines[-1] += eol
        lines.append(new + eol)

    @staticmethod
    def _swap(lines, n, new):
        body = lines[n].rstrip("\r\n")
        lines[n] = new + lines[n][len(body):]

    def _folded(self, row):
        """The target's emissive lines that `row`'s line says too."""
        return [e["line"] for e in self.entries if e["file"] == row.file and e["mod"] == row.mod and e.get("into") == row.line
                and e["text"].split()[0] == "emissive"]

    def _others(self, row):
        """The other particles lines of `row`'s kind, below the target: a line of the target's replaces them all."""
        return [r for r in self.rows() if r.entry.word == "particles" and r.entry.key() == row.entry.key() and r.file == row.file
                and r.mod != self.target and not r.same_as(row)]

    def set(self, row, values=None, entry=None):
        """`row` with these numbers ({"radius": 5.0}), or as `entry`, in the target's layer."""
        self._check(row)
        new = entry or Entry(row.value)
        new.values.update(values or {})
        lines = self._lines(self.text(row.file))
        if row.mod == self.target:
            self._swap(lines, row.line, new.text())
            for n in sorted(self._folded(row), reverse=True):
                del lines[n]
        else:
            if new.word in ("light", "emit"):
                new.without("was", 3)
                if new.option("id", 1) is None:
                    new.tail += ["was"] + Entry(row.value).place()
            elif new.key() != row.entry.key():  # (an interior's box, a class turned off: what it was about changed)
                self._append(lines, self._remove_line(row))
            others = self._others(row) if new.word == "particles" else []
            self._append(lines, new.text())
            for r in others:
                self._append(lines, r.value)
        self._put({row.file: "".join(lines)})

    def _remove_line(self, row):
        e = row.entry
        if e.word == "light" or e.word == "emit":
            named = e.option("id", 1)
            return " ".join(["remove", e.word] + e.head + (["id"] + named if named else e.place()))
        if e.word in ("emissive", "material"):
            return " ".join(["remove", e.word] + e.head)
        if e.word == "particles":
            return "remove particles " + e.tail[0]
        if e.word in ("noauto", "interior", "interior_set"):
            return " ".join(["remove", e.word] + e.tail)
        return "remove " + e.word

    def _below(self, row):
        """The remove line that keeps away what the target's line `row` had replaced, or None."""
        raw = Entry(row.raw)
        for e in self.entries:
            if e["file"] != row.file or not e["overridden"] or self._order(row.file, e["mod"]) >= self._order(row.file, self.target):
                continue
            o = Entry(e["value"])
            if raw.key() is not None:
                if o.key() == raw.key():
                    return self._remove_line(row)
            elif o.word == raw.word and o.head == raw.head:
                was, name = raw.option("was", 3), raw.option("id", 1)
                if was and o.place() == [num(v) for v in was]:
                    return " ".join(["remove", raw.word] + raw.head + was)
                if name and o.option("id", 1) == name:
                    return self._remove_line(row)
        return None

    def remove(self, row):
        self._check(row)
        lines = self._lines(self.text(row.file))
        if row.mod == self.target:
            same_kind = [r for r in self.rows() if r.entry.word == "particles" and r.entry.key() == row.entry.key() and not r.same_as(row)]
            keep = None if row.entry.word == "particles" and same_kind else self._below(row)
            if keep is not None:
                self._swap(lines, row.line, keep)
            for n in sorted(self._folded(row) + ([row.line] if keep is None else []), reverse=True):
                del lines[n]
        else:
            others = self._others(row) if row.entry.word == "particles" else []
            for text in [r.value for r in others] or [self._remove_line(row)]:
                self._append(lines, text)
        self._put({row.file: "".join(lines)})

    def add(self, line, file="level"):
        """A new line; a light's or an emit's gets an id (a mod's, or a later edit, finds it by that)."""
        new = Entry(line)
        if new.word in ("emissive", "material"):
            old = next((r for r in self.rows() if r.entry.key() == new.key() and (r.file == file or file == "level" and r.mod == self.target)), None)
            if old is not None and old.file == file:
                return self.set(old, entry=new)
        if new.word in ("light", "emit") and new.option("id", 1) is None:
            used = {e.split()[e.split().index("id") + 1] for e in (x["text"] for x in self.entries) if " id " in e}
            n = 1
            while "%s-%d" % (new.word, n) in used:
                n += 1
            new.tail += ["id", "%s-%d" % (new.word, n)]
        lines = self._lines(self.text(file))
        self._append(lines, new.text())
        self._put({file: "".join(lines)})
