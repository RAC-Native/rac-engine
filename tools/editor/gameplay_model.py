#!/usr/bin/env python3
"""tools/editor/gameplay_model.py - the editor's model of a RAC3 level: its instances (mobys, ties, shrubs) on the
gameplay source (tools/cook/rac3_gameplay.py; docs/modding.md, section 8, "RAC3's level source"). The same interface as
level_model.LevelModel, so rac_editor.py edits either: entities() with kind, name(), points(), position(), move_by(),
move_to(), text() / set_text() (here the record as one line of JSON), and the model's changed(), save().

Every edit changes only its own record: the document saved with no edit is the file it was read from, and the gameplay
file it writes (rac3_gameplay.py to-bin) differs from the disc's only in the edited records' bytes (tests/editor).

    python3 tools/editor/gameplay_model.py list <level.json>
    python3 tools/editor/gameplay_model.py move <level.json> <id> <x> <y> <z> [out]
    python3 tools/editor/gameplay_model.py copy <level.json> <id> <dx> <dy> <dz>      (rac1: a copy of a moby, tie, shrub)
    python3 tools/editor/gameplay_model.py remove <level.json> <id>                   (rac1: a moby)
    python3 tools/editor/gameplay_model.py cook <level.json> <rac1 assets> <mod dir>  (rac1: the mod's disc files)
"""
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cook"))
import rac3_gameplay  # noqa: E402


def _f32(v):
    """v as the float32 the file will hold (so a position read back is what is shown)."""
    return rac3_gameplay.struct.unpack("<f", rac3_gameplay.struct.pack("<f", v))[0]


class Instance:
    def __init__(self, eid, kind, index, record, game="rac3"):
        self.id = eid
        self.game = game          # its file's layout (rac3_gameplay.LAYOUTS)
        self.kind = kind
        self.index = index        # its place in its kind's block
        self.record = record      # the document's record (edited in place)
        self.section = None       # (one level: no sections)

    def name(self):
        return f"class {self.record.get('class')}"

    def points(self):
        p = self.record.get("position")
        if not isinstance(p, list) or len(p) != 3 or not all(isinstance(v, (int, float)) for v in p):
            return []
        return [tuple(p)]

    def position(self):
        pts = self.points()
        return pts[0] if pts else None

    def move_by(self, dx, dy, dz):
        if not self.points():
            raise ValueError(f"entity {self.id} ({self.kind}) has no position to move")
        p = self.record["position"]
        for c, d in enumerate((dx, dy, dz)):
            if d != 0:
                p[c] = _f32(p[c] + d)

    def move_to(self, x, y, z):
        p = self.position()
        if p is None:
            raise ValueError(f"entity {self.id} ({self.kind}) has no position to move")
        self.move_by(x - p[0], y - p[1], z - p[2])

    def text(self):
        return json.dumps(self.record, separators=(", ", ": "))

    def set_text(self, line):
        rec = json.loads(line)
        if not isinstance(rec, dict):
            raise ValueError("a record is a JSON object")
        size = rac3_gameplay.layout(self.game)[1][self.kind][2]
        rac3_gameplay.encode_record(self.kind, size, rec, self.game)  # (refuses a field it does not know before anything changes)
        self.record.clear()
        self.record.update(rec)


class GameplayModel:
    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            self.original = f.read()
        self.doc = json.loads(self.original)
        rac3_gameplay.from_doc(self.doc)  # (refuses a document it cannot write back)

    def entities(self, all_lines=False):
        out = []
        for kind, i, rec in rac3_gameplay.instances(self.doc):
            out.append(Instance(len(out) + 1, kind, i, rec, self.doc["game"]))
        return out

    def entity(self, eid):
        ents = self.entities()
        if 1 <= eid <= len(ents):
            return ents[eid - 1]
        raise KeyError(f"no entity {eid}")

    def text(self):
        return json.dumps(self.doc, indent=1) + "\n"

    def changed(self):
        return json.loads(self.original) != self.doc

    def save(self, path=None):
        data = self.text().encode("utf-8") if self.changed() else self.original
        with open(path or self.path, "wb") as f:
            f.write(data)
        if path is None or os.path.abspath(path) == os.path.abspath(self.path):
            self.original = data

    def copy(self, ent, dx, dy, dz):
        """rac1: a copy of `ent` (a moby, tie or shrub of the level) moved by (dx, dy, dz): rac1_add_moby (appended, a uid
        of its own, its pvars copied) or rac1_add_static (after its class's last). Returns the copy's entity."""
        if self.doc.get("game") != "rac1":
            raise ValueError("copying is rac1's for now")
        p = ent.position()
        to = (p[0] + dx, p[1] + dy, p[2] + dz)
        if ent.kind == "moby":
            i = rac3_gameplay.rac1_add_moby(self.doc, ent.index, to)
        elif ent.kind in ("tie", "shrub"):
            i = rac3_gameplay.rac1_add_static(self.doc, ent.kind, ent.index, to)
        else:
            raise ValueError(f"a {ent.kind} is not copied")
        return next(e for e in self.entities() if e.kind == ent.kind and e.index == i)

    def remove(self, ent):
        """rac1: `ent` (a moby) taken out, the moby links and groups renamed (rac1_remove_moby)."""
        if self.doc.get("game") != "rac1" or ent.kind != "moby":
            raise ValueError("only a rac1 moby is removed (ties and shrubs are not)")
        rac3_gameplay.rac1_remove_moby(self.doc, ent.index)

    def cook(self, assets, mod_dir):
        """rac1: the document's disc files (rac1_collision.rac1_mod_files: the gameplay file, its PAL twin, data.wad when a
        tie's collision moved) written under `mod_dir`/disc, and its mod.json if it has none. Returns the paths."""
        import rac1_collision
        out = []
        for rel, data in rac1_collision.rac1_mod_files(assets, self.doc).items():
            path = os.path.join(mod_dir, "disc", rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as f:
                f.write(data)
            out.append(path)
        meta = os.path.join(mod_dir, "mod.json")
        if not os.path.exists(meta):
            with open(meta, "w") as f:
                json.dump({"name": os.path.basename(os.path.normpath(mod_dir)), "author": "rac-editor", "version": "1",
                           "description": f"level {self.doc['level']} edited in the engine's editor"}, f)
                f.write("\n")
        return out

    def gameplay_file(self):
        """The gameplay file the document gives (unpacked)."""
        return rac3_gameplay.from_doc(self.doc)


def main(argv):
    if len(argv) >= 3 and argv[1] == "list":
        m = GameplayModel(argv[2])
        for e in m.entities():
            p = e.position()
            print(f"{e.id:5} {e.kind:6} {e.name():12} ({p[0]:.2f}, {p[1]:.2f}, {p[2]:.2f})")
        return 0
    if len(argv) >= 7 and argv[1] == "move":
        m = GameplayModel(argv[2])
        m.entity(int(argv[3])).move_to(float(argv[4]), float(argv[5]), float(argv[6]))
        m.save(argv[7] if len(argv) > 7 else None)
        return 0
    if len(argv) == 7 and argv[1] == "copy":
        m = GameplayModel(argv[2])
        e = m.copy(m.entity(int(argv[3])), float(argv[4]), float(argv[5]), float(argv[6]))
        m.save()
        print(f"entity {e.id}: a copy of {argv[3]}")
        return 0
    if len(argv) == 4 and argv[1] == "remove":
        m = GameplayModel(argv[2])
        m.remove(m.entity(int(argv[3])))
        m.save()
        return 0
    if len(argv) == 5 and argv[1] == "cook":
        for path in GameplayModel(argv[2]).cook(argv[3], argv[4]):
            print(path)
        return 0
    print(__doc__.strip().split("\n\n")[-1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
