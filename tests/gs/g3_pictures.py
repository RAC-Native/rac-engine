#!/usr/bin/env python3
"""docs/gs.md section 12: rac2's pictures (RAC2_DUMP_PICTURE) against the engine's (G3E_DUMP_PICTURE), from one run.
    g3_pictures.py <rac2's dir> <the engine's dir>
Each core numbers its pictures by its own vsyncs (rac2's from its start, the engine's from the window's): the offset between the
two is the one most pictures agree at, searched over the first engine pictures. Prints the pictures that differ (pixels, and the
largest channel difference) and exits 1 if any does."""
import pathlib, re, sys
from collections import Counter

def load(d):
    out = {}
    for p in pathlib.Path(d).glob("picture_*.ppm"):
        out[int(re.search(r"picture_(\d+)", p.name).group(1))] = p.read_bytes()
    return out

def body(b):  # (P6 header: four tokens)
    parts = b.split(b"\n", 3)
    return parts[1], parts[3]

a, e = load(sys.argv[1]), load(sys.argv[2])
if not a or not e:
    sys.exit(f"g3_pictures: rac2 {len(a)}, engine {len(e)} pictures")
votes = Counter()
for n in sorted(e)[:20]:
    for m, pic in a.items():
        if pic == e[n]:
            votes[m - n] += 1
if not votes:
    sys.exit("g3_pictures: no engine picture among the first 20 is one of rac2's")
off, nv = votes.most_common(1)[0]
same = differ = missing = 0
for n in sorted(e):
    m = n + off
    if m not in a:
        missing += 1
        continue
    if a[m] == e[n]:
        same += 1
        continue
    differ += 1
    (sa, pa), (sb, pb) = body(a[m]), body(e[n])
    if sa != sb:
        print(f"g3_pictures: engine {n} / rac2 {m}: sizes {sb.decode()} and {sa.decode()}")
        continue
    px = sum(1 for i in range(0, len(pa), 3) if pa[i:i + 3] != pb[i:i + 3])
    big = max(abs(x - y) for x, y in zip(pa, pb))
    print(f"g3_pictures: engine {n} / rac2 {m}: {px} pixels differ (by up to {big})")
print(f"g3_pictures: offset {off} ({nv} of the first votes); {same} the same, {differ} differ, {missing} without rac2's")
sys.exit(1 if differ else 0)
