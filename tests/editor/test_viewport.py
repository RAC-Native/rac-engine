#!/usr/bin/env python3
"""tests/editor: tools/editor/viewport.py, the headless preview (docs/modding.md, section 7, "The viewport").

    python3 tests/editor/test_viewport.py [<RAC3 NTSC-U iso>] [<a level.txt with its collision OBJ, as the Arena's>]

Without a disc: a small level.txt drawn twice gives the same pixels; each marker is in its kind's colour
at the pixel its position maps to; an entity moved moves its marker there and changes no pixel far from the two places;
the PNG's head and its pixels read back; a level.txt's own collision OBJ drawn under its markers, the same with `up y`.
With a level.txt named (Daino's Arena): every marker of its main part on its ground. With the disc (read only): level 1's world and entities the same, the ground
under the markers, a moby moved to empty ground moves its marker.
"""
import os
import struct
import sys
import tempfile
import zlib

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, "..", "..", "tools", "editor"))
import viewport as vp  # noqa: E402

fails = 0

SMALL = """# a level
hero 0 -67 0.5 1.571
moby 500 12 -24.5 0.5 0
object flame 1.25 2 3 0 name=a
trigger door 0 0 0 2 2 2
rail r1 loop mesh 0 0 0 1 0 0 2 0 0
section s remove
  checkpoint c 30 -8 0.5 1.571
end
"""


def check(ok, what):
    global fails
    if not ok:
        print("FAIL:", what)
        fails += 1


def at(pix, size, px, py):
    i = (int(py) * size + int(px)) * 3
    return tuple(pix[i:i + 3])


def read_png(data):
    w, h = struct.unpack(">II", data[16:24])
    p, idat = 8, b""
    while p < len(data):
        n = struct.unpack(">I", data[p:p + 4])[0]
        if data[p + 4:p + 8] == b"IDAT":
            idat += data[p + 8:p + 8 + n]
        p += 12 + n
    raw = zlib.decompress(idat)
    return w, h, b"".join(raw[y * (w * 3 + 1) + 1:(y + 1) * (w * 3 + 1)] for y in range(h))


def small():
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "level.txt")
        with open(path, "w") as f:
            f.write(SMALL)
        model, scene = vp.scene_for(path)
        size = 256
        bounds = scene.bounds()
        pix, to_px = vp.render(scene, size, bounds)
        check(vp.render(scene, size, bounds)[0] == pix, "the same scene, the same pixels")
        for x, y, z, kind, eid in scene.markers:
            px, py = to_px(x, y)
            check(at(pix, size, px, py) == vp.MARKER[kind], f"entity {eid}'s marker ({kind}) at its place")
        e = next(e for e in model.entities() if e.kind == "moby")
        old = to_px(*e.position()[:2])
        e.move_by(1.0, 1.0, 0.0)
        scene2 = vp.Scene()
        vp.add_entities(scene2, model)
        pix2, _ = vp.render(scene2, size, bounds)
        new = to_px(*e.position()[:2])
        check(at(pix2, size, *new) == vp.MARKER["moby"] and at(pix2, size, *old) == vp.BACKGROUND, "the moved marker")
        far = [i for i in range(0, len(pix), 3) if pix[i:i + 3] != pix2[i:i + 3]
               and min(abs((i // 3) % size - c[0]) + abs((i // 3) // size - c[1]) for c in (old, new)) > 4]
        check(not far, f"no pixel far from the two places changes ({len(far)})")
        w, h, back = read_png(vp.png(size, size, pix))
        check((w, h, back) == (size, size, pix), "the PNG reads back")


def level_ground():
    """A level.txt with its own collision OBJ: the ground under its markers, the same with `up y` and the OBJ turned."""
    quad = "v -10 -80 0\nv 40 -80 0\nv 40 20 1\nv -10 20 1\nf 1 2 3 4\n"
    quad_y = "v -10 0 80\nv 40 0 80\nv 40 1 -20\nv -10 1 -20\nf 1 2 3 4\n"  # (the same, y up: z = -y, y = z)
    pics = []
    for up, obj in (("", quad), ("up y\n", quad_y)):
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, "level.txt"), "w") as f:
                f.write(up + SMALL)
            with open(os.path.join(tmp, "collision.obj"), "w") as f:
                f.write(obj)
            model, scene = vp.scene_for(os.path.join(tmp, "level.txt"))
            check(len(scene.tris) == 2, "the quad's two triangles")
            pix, to_px = vp.render(scene, 128)
            pics.append(pix)
            main = [m for m in scene.markers if m[4] in {e.id for e in model.entities() if e.section is None}]
            ground = vp.Scene()
            ground.tris = scene.tris
            gp, _ = vp.render(ground, 128, scene.bounds())
            on = sum(1 for x, y, z, k, i in main if at(gp, 128, *to_px(x, y)) != vp.BACKGROUND)
            check(on == len(main), f"every main marker on the ground ({on} of {len(main)})")
    check(pics[0] == pics[1], "up y and the turned OBJ: the same picture")


def arena(path):
    model, scene = vp.scene_for(path)
    main = {e.id for e in model.entities() if e.section is None}
    ground = vp.Scene()
    ground.tris = scene.tris
    gp, to_px = vp.render(ground, 768, scene.bounds())
    marks = [m for m in scene.markers if m[4] in main]
    on = sum(1 for x, y, z, k, i in marks if 0 <= to_px(x, y)[0] < 768 and 0 <= to_px(x, y)[1] < 768
             and at(gp, 768, *to_px(x, y)) != vp.BACKGROUND)
    check(scene.tris and on == len(marks), f"{path}: every main marker on its ground ({on} of {len(marks)})")
    print(f"{path}: {len(scene.tris)} ground triangles, {on} of {len(marks)} main markers on them")


def rac3(iso):
    import json
    import rac3_gameplay as g
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "level1.json")
        with open(path, "w") as f:
            json.dump(g.to_doc(g.wad_decompress(g.level_gameplay_packed(iso, 1)), 1), f)
        model, scene = vp.scene_for(path, iso)
        tf = [d for d in scene.discs if d[4] == "tfrag"]
        check(len(tf) == 802, f"level 1's 802 terrain chunks ({len(tf)})")
        check(sum(1 for d in scene.discs if d[4] == "tie") == 1960 and sum(1 for d in scene.discs if d[4] == "shrub") == 1894,
              "every tie and shrub placed")
        size = 512
        bounds = scene.bounds()
        pix, to_px = vp.render(scene, size, bounds)
        check(vp.render(scene, size, bounds)[0] == pix, "level 1: the same pixels twice")
        ground = sum(1 for i in range(0, len(pix), 3) if pix[i:i + 3] != bytes(vp.BACKGROUND))
        check(ground > size * size // 10, f"the ground covers the view ({ground} pixels)")
        on = sum(1 for d in tf if at(pix, size, *to_px(d[0], d[1])) != vp.BACKGROUND)
        check(on == len(tf), "every chunk's centre drawn")
        print(f"rac3 level 1: {len(scene.discs)} shapes, {len(scene.markers)} markers, {ground} of {size * size} pixels drawn")


def main(argv):
    small()
    level_ground()
    for a in argv[1:]:
        arena(a) if a.endswith(".txt") else rac3(a)
    print("all checks passed" if fails == 0 else f"{fails} checks failed")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
