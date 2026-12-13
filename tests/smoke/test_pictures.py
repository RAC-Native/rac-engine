#!/usr/bin/env python3
"""The picture checks on made-up pictures (no game's): each planted defect is past its limit, the sound picture is not."""
import os
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tools/smoke"))
sys.dont_write_bytecode = True
import pictures  # noqa: E402

H, N, W = 288, 384, 1024  # the height, the 4:3 width, the wide one
rng = np.random.default_rng(1)
wide = np.kron(rng.integers(60, 180, (H // 8, W // 8, 3)), np.ones((8, 8, 1))).astype(np.uint8)
x = (W - N) // 2


def put(a, x0, y0, x1, y1, colour):
    a = a.copy()
    a[y0:y1, x0:x1] = colour
    return a


def shot(d, n, a):
    os.makedirs(d, exist_ok=True)
    with open(pictures.path(d, n), "wb") as f:
        f.write(b"P6\n%d %d\n255\n" % (a.shape[1], a.shape[0]) + a.tobytes())


menu = put(wide, x + 100, 60, x + 280, 220, (200, 120, 20))
blue = put(put(wide, 0, 0, x, H, (0, 0, 107)), x + N, 0, W, H, (0, 0, 107))
centre, sides, edge = {"kind": "centre", "against": "4x3", "limit": 20}, {"kind": "sides", "limit": 10}, {"kind": "edge", "limit": 10}
glow = {"kind": "region", "box": [-0.3, 0.3, 0.0, 0.6], "channels": [-1, 0, 1], "limit": 60}
smooth = np.full((H, W, 3), 90, np.uint8)
fire = {"kind": "height", "against": "4x3", "box": [-0.2, 0.2, 0.2, 0.8], "hot": [190, 170, 130], "limit": 25}
flame = put(wide, W // 2 - 30, 80, W // 2 + 30, 180, (250, 230, 40))
CASES = [  # name, the check, the wide picture, the 4:3 one, passes
    ("the menu's shape kept", centre, menu, menu[:, x:x + N], True),
    ("the menu stretched", centre, put(wide, x - 90, 60, x + N + 90, 220, (200, 120, 20)), menu[:, x:x + N], False),
    ("another height", centre, menu, menu[:96, x:x + N], None),
    ("black sides", sides, put(put(wide, 0, 0, x, H, 0), x + N, 0, W, H, 0), None, True),
    ("blue sides", sides, blue, None, False),
    ("a 4:3 picture's sides", sides, blue[:, x:x + N], None, None),
    ("no strip at the edge", edge, smooth, None, True),
    ("a strip at the edge", edge, put(smooth, W - 6, 0, W, H, 20), None, False),
    ("no glow on the wall", glow, smooth, None, True),
    ("a glow on the wall", glow, put(smooth, W // 2 - 90, 80, W // 2, 180, (40, 200, 240)), None, False),
    ("a flame's height kept", fire, flame, flame[:, x:x + N], True),
    ("a flame squashed", fire, put(wide, W // 2 - 30, 111, W // 2 + 30, 149, (250, 230, 40)), flame[:, x:x + N], False),
    ("a flame gone", fire, wide, flame[:, x:x + N], False),
    ("no flame in either", fire, wide, wide[:, x:x + N], None),
]
bad = 0
for name, check, a, b, want in CASES:
    with tempfile.TemporaryDirectory() as d:
        shot(d, 7, a)
        if b is not None:
            shot(d + "/4x3", 7, b)
        ok, said, _ = pictures.judge(d, dict(check, shots=[7]))
        bad += ok is not want
        print("%-24s %s %s" % (name, "ok" if ok is want else "WRONG", said))
thing = put(wide, 400, 100, 440, 140, 250)
for name, seq, want in [("a thing there", [thing] * 5, True), ("a thing that flickers", [thing, thing, wide, thing, thing], False),
                        ("a thing that goes away", [thing, thing, wide, wide, wide], True), ("a picture missing", [thing] * 4, None)]:
    with tempfile.TemporaryDirectory() as d:
        for i, a in enumerate(seq):
            shot(d, i, a)
        ok, said, _ = pictures.judge(d, {"kind": "flicker", "shots": "0-4", "limit": 0})
        bad += ok is not want
        print("%-24s %s %s" % (name, "ok" if ok is want else "WRONG", said))
sys.exit(1 if bad else 0)
