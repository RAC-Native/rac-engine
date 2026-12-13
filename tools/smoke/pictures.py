"""The smoke run's picture checks (docs/testing.md): the defects a player sees at once, measured on a run's own screenshots
(shot_<frame>.ppm in the run's directory), with no accepted picture to compare with.

A scenario's "pictures": check name -> {"kind", "shots" (frames, or "a-b" / "a-b/step"), "limit", ..}. Kinds, and what "value" is:
  centre   the middle of a wide picture against the same frame of a narrower run ("against": a variant's name, 4:3 or 21:9): the % of 16 x 16 blocks
           that differ by more than 12 of 255. A menu stretched with the picture, a thing missing in the wide view.
  sides    the % of the side bands (outside the 4:3 middle) that is one flat colour, black aside: a clear that shows through.
  edge     the largest step (of 255) between two neighbouring columns in the last 20 at either side: a strip left out of a full-screen effect.
  flicker  the frames, in runs of consecutive shots, where "blocks" (3) blocks or more differ from both neighbours while those agree.
  region   the mean of "channels" [r, g, b] . colour over "box" [x0, y0, x1, y1], in picture heights, x from the middle: a light's glow
           where none belongs.
  height   how far, in %, the height of a flame in "box" is from its height in the narrower run ("against"): the rows with a quarter or
           more of the fullest row's hot pixels, "hot" [least red, least green, most blue]. Effects squashed with the widened view.
The worst shot counts. A missing shot: not measured.
"""
import os

import numpy as np

B = 16


def frames(spec):
    out = []
    for s in spec if isinstance(spec, list) else [spec]:
        if isinstance(s, int):
            out.append(s)
            continue
        r, _, step = s.partition("/")
        a, b = r.split("-")
        out += range(int(a), int(b) + 1, int(step or 1))
    return out


def read(path):
    """a binary PPM as height x width x 3"""
    with open(path, "rb") as f:
        head = []
        while len(head) < 4:
            head += f.readline().split(b"#")[0].split()
        w, h = int(head[1]), int(head[2])
        return np.frombuffer(f.read(w * h * 3), np.uint8).reshape(h, w, 3)


def blocks(a):
    """-> rows x columns x the block's pixels x 3"""
    h, w = a.shape[0] // B, a.shape[1] // B
    return a[:h * B, :w * B].reshape(h, B, w, B, 3).transpose(0, 2, 1, 3, 4).reshape(h, w, B * B, 3).astype(np.float32)


def centre(a, b, c):
    w = b.shape[1]
    if a.shape[0] != b.shape[0] or a.shape[1] < w:
        raise ValueError("%s against %s" % (a.shape, b.shape))
    x = (a.shape[1] - w) // 2
    d = np.abs(blocks(a[:, x:x + w]).mean(2) - blocks(b).mean(2)).mean(2)
    return 100 * float((d > 12).mean())


def sides(a, c):
    h, w = a.shape[:2]
    x = (w - h * 4 // 3) // 2
    if x < B:
        raise ValueError("not a wide picture")
    b = np.concatenate([blocks(a[:, :x]).reshape(-1, B * B, 3), blocks(a[:, w - x:]).reshape(-1, B * B, 3)])
    m = b.mean(1)
    flat = m[(b.std(1).max(1) < 0.5) & (m.max(1) > 16)].round()
    return 100 * float(np.unique(flat, axis=0, return_counts=True)[1].max()) / len(b) if len(flat) else 0.0


def edge(a, c):
    l = a.astype(np.float32).mean(2)
    return float(max(np.abs(np.median(np.diff(s, axis=1), axis=0)).max() for s in (l[:, :20], l[:, -20:])))


def region(a, c):
    h, w = a.shape[:2]
    x0, y0, x1, y1 = c["box"]
    part = a[int(y0 * h):int(y1 * h), int(w / 2 + x0 * h):int(w / 2 + x1 * h)].astype(np.float32)
    return float((part.mean((0, 1)) * np.array(c["channels"])).sum())


def rows_hot(a, c):
    h, w = a.shape[:2]
    x0, y0, x1, y1 = c["box"]
    p = a[int(y0 * h):int(y1 * h), int(w / 2 + x0 * h):int(w / 2 + x1 * h)]
    r, g, b = c["hot"]
    n = ((p[..., 0] > r) & (p[..., 1] > g) & (p[..., 2] < b)).sum(1)
    return int((n >= n.max() / 4).sum()) if n.max() >= B else 0


def height(a, b, c):
    """a flame gone altogether is 100 % off; none in the narrower run: nothing to measure"""
    n = rows_hot(b, c)
    if n == 0:
        raise ValueError("no flame in the box of the picture to compare with")
    return 100 * abs(rows_hot(a, c) / n - 1)


def flicker(out, shots, c):
    got, bad = {}, []
    small = lambda n: blocks(read(path(out, n))).mean((2, 3))
    for n in shots:
        if n - 1 not in shots or n + 1 not in shots:
            continue
        for k in (n - 1, n, n + 1):
            if k not in got:
                got[k] = small(k)
        got.pop(n - 2, None)
        p, q, r = got[n - 1], got[n], got[n + 1]
        m = (np.minimum(np.abs(q - p), np.abs(q - r)) > 12) & (np.abs(p - r) < 5)
        if m.sum() >= c.get("blocks", 3):
            y, x = np.nonzero(m)
            bad.append("%d (%d blocks near %d, %d)" % (n, m.sum(), x.mean() * B, y.mean() * B))
    return len(bad), ", ".join(bad[:4])


def path(out, n):
    return os.path.join(out, "shot_%d.ppm" % n)


def judge(out, c):
    """-> passed (None: not measured), what is said, the value"""
    shots = frames(c["shots"])
    other = os.path.join(out, c["against"]) if "against" in c else None
    missing = [p for d in (out, other) if d for p in (path(d, n) for n in shots) if not os.path.exists(p)]
    if missing:
        return None, "%d pictures missing: %s" % (len(missing), missing[0]), None
    try:
        if c["kind"] == "flicker":
            v, where = flicker(out, shots, c)
            return v <= c["limit"], "%d frames of %d (limit %g) %s" % (v, len(shots), c["limit"], where), v
        f = {"sides": sides, "edge": edge, "region": region}.get(c["kind"])
        pair = {"centre": centre, "height": height}.get(c["kind"])
        vs = [(pair(read(path(out, n)), read(path(other, n)), c) if pair else f(read(path(out, n)), c), n) for n in shots]
    except ValueError as e:
        return None, "a picture not read: %s" % e, None
    v, n = max(vs)
    unit = {"centre": "%% of the middle differs from %s" % c.get("against"), "sides": "% of the sides one flat colour", "edge": " levels of step at the edge",
            "region": " of colour in the box", "height": "%% off the flame's height in %s" % c.get("against")}[c["kind"]]
    return v <= c["limit"], "%.1f%s at frame %d (limit %g)" % (v, unit, n, c["limit"]), round(v, 1)
