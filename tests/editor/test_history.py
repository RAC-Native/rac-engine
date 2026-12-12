#!/usr/bin/env python3
"""The editor's undo (tools/editor/history.py): random edits of documents like the models', every step back and forth the
same text, the entries the same objects; the level source's model over it. No game needed: python3 tests/editor/test_history.py"""
import json
import os
import random
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "editor"))
import level_model  # noqa: E402
from history import History  # noqa: E402

LEVEL = """level night
start 1 2 3 0
moby 500 4 5 6 0
section one
  moby 13 7 8 9 0
end
moby 500 10 11 12 0
"""


def random_edit(rng, doc):
    recs = doc["records"]
    what = rng.randrange(7)
    if what == 0:
        recs.insert(rng.randrange(len(recs) + 1), {"class": rng.randrange(99), "pos": [rng.random() for _ in range(3)]})
    elif what == 1 and len(recs) > 1:
        del recs[rng.randrange(len(recs))]
    elif what == 2:
        rng.choice(recs)["pos"][rng.randrange(3)] = rng.random()
    elif what == 3:
        r = rng.choice(recs)  # (Apply: the record cleared and filled again, its list another)
        new = dict(r, pos=[0.0, 1.0, rng.random()], extra=rng.randrange(9))
        r.clear()
        r.update(new)
    elif what == 4:
        doc["links"] = [[r["class"]] for r in recs]
    elif what == 5:
        rng.choice(recs).pop("extra", None)
    elif len(recs) > 1:
        recs.append(recs.pop(0))


def main():
    rng = random.Random(5)
    for _ in range(60):
        doc = {"records": [{"class": i, "pos": [0.0, 0.0, float(i)]} for i in range(8)], "links": []}
        h = History(doc)
        texts, who = [json.dumps(doc)], [[id(r) for r in doc["records"]]]
        for _ in range(40):
            if rng.random() < 0.3:  # (some way back, then on or another way)
                for _ in range(rng.randrange(1, 6)):
                    was = h.at
                    assert h.undo() == (was > 0) and h.at == max(0, was - 1)
                for _ in range(rng.randrange(0, 4)):
                    h.redo()
                assert json.dumps(doc) == texts[h.at] and [id(r) for r in doc["records"]] == who[h.at]
            random_edit(rng, doc)
            if h.record():
                texts[h.at:], who[h.at:] = [json.dumps(doc)], [[id(r) for r in doc["records"]]]
            assert json.dumps(doc) == texts[h.at]
        while h.undo():
            assert json.dumps(doc) == texts[h.at] and [id(r) for r in doc["records"]] == who[h.at]
        assert h.at == 0 and not h.undo()
        while h.redo():
            assert json.dumps(doc) == texts[h.at] and [id(r) for r in doc["records"]] == who[h.at]
        assert h.at == len(texts) - 1
    # 1 and 1.0, True: not the same edit
    doc = {"a": 1}
    h = History(doc)
    doc["a"] = 1.0
    assert h.record() and h.undo() and type(doc["a"]) is int
    # the limit: the oldest steps go
    h = History(doc, limit=3)
    for i in range(10):
        doc["a"] = i + 5
        h.record()
    assert [h.undo() for _ in range(4)] == [True, True, True, False] and doc["a"] == 11
    # an edit nobody recorded is undone too, and nothing recorded after an undo keeps redo
    doc["a"] = 50
    assert h.undo() and doc["a"] == 11 and not h.record() and h.redo() and doc["a"] == 50

    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "level.txt")
        with open(path, "w") as f:
            f.write(LEVEL)
        m = level_model.open_model(path)
        h = History(m.doc)
        e = next(e for e in m.entities() if e.kind == "moby")
        e.move_by(1, 0, 0)
        assert h.record() and m.changed()
        m.remove(e)
        assert h.record()
        n = len(m.entities())
        assert h.undo() and len(m.entities()) == n + 1 and any(x.entry is e.entry for x in m.entities())
        assert h.undo() and not m.changed() and m.text() == LEVEL
        assert h.redo() and h.redo() and not h.redo() and len(m.entities()) == n
    print("history: all checks passed")


if __name__ == "__main__":
    main()
