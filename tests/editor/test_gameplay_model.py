#!/usr/bin/env python3
"""tests/editor: tools/editor/gameplay_model.py on a RAC3 level (docs/modding.md, section 8).

    python3 tests/editor/test_gameplay_model.py <RAC3 NTSC-U iso> [level]

Reads the level's gameplay file from the player's disc (read only; level 1 unless named) into a document in a temporary
folder, then: saved with no edit the document is byte-identical; for one moby, one tie and one shrub, a move changes only
that record's position bytes in the gameplay file, and the move back gives the disc's file again; a record's text set
with a field the format does not know is refused and leaves it as it was; open_model picks this model for the document.
"""
import json
import os
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, "..", "..", "tools", "editor"))
sys.path.insert(0, os.path.join(here, "..", "..", "tools", "cook"))
import gameplay_model as gm  # noqa: E402
import level_model as lm  # noqa: E402
import rac3_gameplay as g  # noqa: E402

fails = 0


def check(ok, what):
    global fails
    if not ok:
        print("FAIL:", what)
        fails += 1


def main(argv):
    if len(argv) < 2:
        print(__doc__.strip().split("\n\n")[1])
        return 2
    level = int(argv[2]) if len(argv) > 2 else 1
    disc = g.wad_decompress(g.level_gameplay_packed(argv[1], level))
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, f"level{level}.json")
        with open(path, "w") as f:
            json.dump(g.to_doc(disc, level), f, indent=1)
            f.write("\n")
        with open(path, "rb") as f:
            original = f.read()
        m = lm.open_model(path)
        check(isinstance(m, gm.GameplayModel), "open_model picks the gameplay model")
        check(m.gameplay_file() == disc, "the document gives the disc's file")
        m.save()
        with open(path, "rb") as f:
            check(f.read() == original, "saved with no edit: byte-identical")
        ents = m.entities()
        kinds = {}
        for e in ents:
            kinds.setdefault(e.kind, e)
        check(set(kinds) == {"moby", "tie", "shrub"}, f"the three kinds ({sorted(kinds)})")
        print(f"level {level}: {len(ents)} entities ({', '.join(f'{k} {sum(1 for e in ents if e.kind == k)}' for k in sorted(kinds))})")
        for kind, e in sorted(kinds.items()):
            before = e.position()
            e.move_by(1.0, 0.0, -0.5)
            moved = m.gameplay_file()
            diff = [i for i in range(len(disc)) if disc[i] != moved[i]]
            check(len(moved) == len(disc) and 0 < len(diff) <= 8, f"{kind}: a move changes a few bytes ({len(diff)})")
            block = g.instance_blocks(disc)[kind]
            start = block[0] + 16 + e.index * block[2]
            check(all(start + 0x40 <= i < start + 0x4c for i in diff), f"{kind}: only its position's bytes")
            e.move_to(*before)
            check(m.gameplay_file() == disc, f"{kind}: moved back, the disc's file")
            text = e.text()
            try:
                e.set_text(text[:-1] + ', "not_a_field": 1}')
                check(False, f"{kind}: an unknown field refused")
            except ValueError:
                pass
            check(e.text() == text, f"{kind}: a refused text leaves the record")
        m.save()
        with open(path, "rb") as f:
            check(json.loads(f.read()) == json.loads(original), "saved after the moves back: the same document")
    print("all checks passed" if fails == 0 else f"{fails} checks failed")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
