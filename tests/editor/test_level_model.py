#!/usr/bin/env python3
"""tests/editor: tools/editor/level_model.py (docs/modding.md, step M5).

    python3 tests/editor/test_level_model.py [<level.txt> ...]

With no argument, a small level written here; with arguments (Daino's Arena's level.txt), each file too. For each level:
saved with no edit it is byte-identical; each entity moved and moved back gives the file back; a move changes its own line
only; a line added then removed gives the file back. The small level also with Windows' line ends, and with both.
"""
import difflib
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "editor"))
import level_model as lm  # noqa: E402

SMALL = """# a level
name Test
hero 0 -67 0.5 1.571
ship none
moby 500 12 -24.5 0.5 0
object flame 1.25 2 3 0 name=a
trigger door 0 0 0 2 2 2
rail r1 loop mesh 0 0 0 1 0 0 2 0 0
section s remove
  checkpoint c 600 -8 0.5 1.571
  entry e 600 -62 16 1.571
end
"""

fail = 0


def check(cond, what):
    global fail
    if not cond:
        print("FAIL", what)
        fail += 1


def changed_lines(a, b):
    return [l for l in difflib.unified_diff(a.splitlines(), b.splitlines(), lineterm="", n=0) if l[:1] in "+-" and l[:3] not in ("+++", "---")]


def run(path):
    m = lm.LevelModel(path)
    original = m.original.decode("utf-8")
    out = path + ".out"
    m.save(out)
    check(open(out, "rb").read() == m.original, f"{path}: saved with no edit, byte-identical")
    ents = m.entities()
    check(len(ents) > 0, f"{path}: entities found")
    for e in ents:
        p = e.position()
        e.move_by(1.5, -2, 0.25)
        lines = changed_lines(original, m.text())
        check(len(lines) == 2, f"{path}: entity {e.id} ({e.kind}): one line changed, got {len(lines)}")
        q = e.position()
        check(all(abs(q[c] - p[c] - d) < 1e-3 for c, d in enumerate((1.5, -2, 0.25))), f"{path}: entity {e.id} moved by the delta")
        e.move_by(-1.5, 2, -0.25)
        back = m.text()
        # (a number's spelling may change once moved: compare the values)
        same = all(
            (x == y) or (lm.is_num(x) and lm.is_num(y) and abs(float(x) - float(y)) < 1e-4)
            for la, lb in zip(original.splitlines(), back.splitlines())
            for x, y in zip(la.split(" "), lb.split(" "))
        ) and len(original.splitlines()) == len(back.splitlines())
        check(same, f"{path}: entity {e.id} moved and back: the same values")
    m = lm.LevelModel(path)
    first = m.entities()[0]
    new = m.add("object flame 1 2 3 0", after=first)
    check(changed_lines(original, m.text()) == ["+object flame 1 2 3 0"] or len(changed_lines(original, m.text())) == 1, f"{path}: an added line")
    m.remove(lm.Entity(0, new, None))
    check(m.text() == original, f"{path}: added and removed: the file back")
    return len(ents)
    os.remove(out)


tmp = tempfile.mkdtemp()
try:
    small = os.path.join(tmp, "level.txt")
    with open(small, "w", newline="\n") as f:
        f.write(SMALL)
    count = run(small)
    m = lm.LevelModel(small)
    kinds = [e.kind for e in m.entities()]
    check(kinds == ["hero", "moby", "object", "trigger", "rail", "checkpoint", "entry"], f"kinds {kinds}")
    rail = [e for e in m.entities() if e.kind == "rail"][0]
    check(rail.points() == [(0, 0, 0), (1, 0, 0), (2, 0, 0)], "the rail's points after its flags")
    m.entity(2).move_to(13, -24.5, 0.5)
    check(changed_lines(SMALL, m.text()) == ["-moby 500 12 -24.5 0.5 0", "+moby 500 13 -24.5 0.5 0"], "a move's line")
    m.add("object flame 9 9 9", section="s")
    check("  object flame 9 9 9\nend" in m.text(), "a line added at a section's end, indented")
    # Windows' line ends: the same entities, the same edits, every line end as it was and the new line's the file's
    crlf = os.path.join(tmp, "crlf.txt")
    for text, new_line in ((SMALL.replace("\n", "\r\n"), "  object flame 9 9 9\r\nend\r\n"),
                           (SMALL.replace("\n", "\r\n").replace("ship none\r\n", "ship none\n"), "  object flame 9 9 9\r\nend\r\n"),
                           (SMALL.replace("ship none\n", "ship none\r\n"), "  object flame 9 9 9\nend\n")):
        with open(crlf, "wb") as f:
            f.write(text.encode())
        check(run(crlf) == count, "Windows' line ends: every entity")
        m = lm.LevelModel(crlf)
        m.entity(2).move_to(13, -24.5, 0.5)
        m.entity(3).set_text("object flame 7 7 7")
        m.save()
        want = text.replace("moby 500 12 ", "moby 500 13 ").replace("object flame 1.25 2 3 0 name=a", "object flame 7 7 7")
        check(open(crlf, "rb").read() == want.encode(), "Windows' line ends: kept by an edit")
        m.add("object flame 9 9 9", section="s")
        check(new_line in m.text(), "Windows' line ends: a new line's")
    for path in sys.argv[1:]:
        copy = os.path.join(tmp, os.path.basename(path))
        shutil.copy(path, copy)
        run(copy)
        print(f"{path}: {len(lm.LevelModel(copy).entities())} entities checked")
finally:
    shutil.rmtree(tmp)
print("level_model: all checks passed" if fail == 0 else f"level_model: {fail} failed")
sys.exit(1 if fail else 0)
