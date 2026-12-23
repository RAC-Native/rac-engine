#!/usr/bin/env python3
"""tests/cook: tools/cook/textures.py and models.py, the asset converters (docs/modding.md, section 4, "L2").

    python3 tests/cook/test_assets.py [<file.mrpt> ...] [<model.obj> ...]

Made here (no game data): an MRPT file of four textures (a picture with mips, one with mip 0 only, one with no data, one
0 x 0 entry that is not a picture) through PNG and back byte for byte; one PNG edited as RGBA: its texture takes the edit,
its palette from its colours, its mips made from it, the others unchanged; a picture of more than 256 colours and one of
another size refused. An OBJ (two objects, two materials, a texture, a quad, negative indices) through glTF and back with
the same triangles; a glTF made here (a node turned 90 degrees, a mirroring scale, a GLB) to the expected OBJ. Files
named on the command line are checked too (an MRPT byte for byte, an OBJ's triangles through glTF).
"""
import base64
import json
import math
import os
import random
import struct
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "cook"))
import models  # noqa: E402
import png  # noqa: E402
import textures  # noqa: E402

fails = 0


def check(ok, what):
    global fails
    if not ok:
        print("FAIL:", what)
        fails += 1


def small_mrpt():
    rnd = random.Random(5)
    pal = bytes(rnd.randrange(256) if i % 4 != 3 else rnd.randrange(0x81) for i in range(1024))
    t1 = {"index": 7, "width": 32, "height": 16, "palette": pal,
          "mips": [bytes(rnd.randrange(40) for _ in range(32 * 16)), bytes(rnd.randrange(40) for _ in range(16 * 8)),
                   bytes(rnd.randrange(40) for _ in range(8 * 4))]}
    t2 = {"index": 9, "width": 4, "height": 4, "palette": pal[::-1], "mips": [bytes(range(16))]}
    t3 = {"index": 11, "width": 32, "height": 32, "palette": bytes(1024), "mips": []}
    t4 = {"index": 0, "width": 0, "height": 0, "palette": pal, "mips": [b"not a picture" * 3]}
    return textures.write_mrpt([t1, t2, t3, t4])


def test_textures(extra):
    data = small_mrpt()
    check(textures.write_mrpt(textures.read_mrpt(data)) == data, "MRPT read and written")
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "t.mrpt")
        with open(src, "wb") as f:
            f.write(data)
        out = os.path.join(tmp, "png")
        check(textures.export(src, out) == 4, "four textures exported")
        check(textures.import_dir(out) == data, "exported and imported: byte-identical")
        listing = json.load(open(os.path.join(out, "textures.json")))["textures"]
        check([("png" in e) for e in listing] == [True, True, False, False], "PNGs for the pictures only")
        # an edit: texture 7 saved as RGBA by "a paint program", one pixel made pure red
        path = os.path.join(out, listing[0]["png"])
        info = png.read(open(path, "rb").read())
        rows = [bytearray(r) for r in png.rgba_rows(info)]
        rows[3][5 * 4:5 * 4 + 4] = bytes((255, 0, 0, 255))
        with open(path, "wb") as f:
            f.write(png.write(32, 16, [bytes(r) for r in rows], 6))
        back = textures.read_mrpt(textures.import_dir(out))
        orig = textures.read_mrpt(data)
        t = back[0]
        shown = [bytes(png.rgba_rows({"type": 3, "rows": [t["mips"][0][y * 32:(y + 1) * 32]],
                                       "palette": textures.shown_palette(t["palette"])[0],
                                       "trns": textures.shown_palette(t["palette"])[1]})[0]) for y in range(16)]
        check(shown == [bytes(r) for r in rows], "the edited texture shows the edited picture")
        check([len(m) for m in t["mips"]] == [512, 128, 32], "its mips made again, the same sizes")
        check(t["mips"][1] == bytes(t["mips"][0][2 * y * 32 + 2 * x] for y in range(8) for x in range(16)), "mip 1 every other pixel")
        check(back[1:] == orig[1:], "the other textures unchanged")
        # refused: more than 256 colours; another size
        many = [bytes(b for x in range(32) for b in (x, y, 0, 255)) for y in range(16)]  # 512 colours
        with open(path, "wb") as f:
            f.write(png.write(32, 16, many, 6))
        try:
            textures.import_dir(out)
            check(False, "more than 256 colours refused")
        except ValueError:
            pass
        with open(path, "wb") as f:
            f.write(png.write(8, 8, [bytes(8 * 4)] * 8, 6))
        try:
            textures.import_dir(out)
            check(False, "another size refused")
        except ValueError:
            pass
    for p in extra:
        with tempfile.TemporaryDirectory() as tmp:
            n = textures.export(p, tmp)
            check(textures.import_dir(tmp) == open(p, "rb").read(), f"{p}: byte-identical")
            print(f"{p}: {n} textures through PNG and back")


OBJ = """mtllib m.mtl
v 0 0 0
v 1 0 0
v 1 1 0
v 0 1 0
v 0 0 2
vt 0 0
vt 1 0
vt 1 1
vt 0 1
o floor
usemtl stone
f 1/1 2/2 3/3 4/4
o post
usemtl metal
f -5/1 -4/2 -1/4
f 2/2 3/3 5/4
"""
MTL = "newmtl stone\nKd 0.5 0.5 0.5\nmap_Kd stone.png\n\nnewmtl metal\nKd 0.8 0.2 0.1\n"


def test_models(extra):
    with tempfile.TemporaryDirectory() as tmp:
        with open(os.path.join(tmp, "a.obj"), "w") as f:
            f.write(OBJ)
        with open(os.path.join(tmp, "m.mtl"), "w") as f:
            f.write(MTL)
        with open(os.path.join(tmp, "stone.png"), "wb") as f:
            f.write(png.write(2, 2, [b"\xff\x00\x00\x00\xff\x00", b"\x00\x00\xff\xff\xff\xff"], 2))
        a = models.triangles(os.path.join(tmp, "a.obj"))
        check(len(a) == 4, "the quad a fan of two, four triangles")
        models.obj_to_gltf(os.path.join(tmp, "a.obj"), os.path.join(tmp, "a.gltf"))
        os.mkdir(os.path.join(tmp, "back"))
        models.gltf_to_obj(os.path.join(tmp, "a.gltf"), os.path.join(tmp, "back", "a.obj"))
        b = models.triangles(os.path.join(tmp, "back", "a.obj"))
        check([[c[0] for c in t] for t in a] == [[c[0] for c in t] for t in b], "positions the same, in order")
        check(all(c[2] == d[2] for s, t in zip(a, b) for c, d in zip(s, t)), "materials the same")
        check(max(abs(c[1][k] - d[1][k]) for s, t in zip(a, b) for c, d in zip(s, t) if c[1] for k in (0, 1)) < 1e-6, "UVs")
        check(open(os.path.join(tmp, "back", "a_0.png"), "rb").read() == open(os.path.join(tmp, "stone.png"), "rb").read(),
              "the texture carried")
        mtl = open(os.path.join(tmp, "back", "a.mtl")).read()
        check("map_Kd a_0.png" in mtl and "Kd 0.8 0.2 0.1" in mtl, "the materials' texture and colour")
        doc = json.load(open(os.path.join(tmp, "a.gltf")))
        p = doc["accessors"][doc["meshes"][1]["primitives"][0]["attributes"]["POSITION"]]
        check(p["max"][1] == 2.0 and p["min"][2] <= -1.0, "glTF is y up: the game's z 2 is y 2, its y 1 is z -1")
        # a glTF made by hand: one triangle, a node turned 90 degrees about x and moved, a second node mirrored in x
        pos = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
        gl = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0, 1]}],
              "nodes": [{"mesh": 0, "rotation": [math.sin(math.pi / 4), 0, 0, math.cos(math.pi / 4)], "translation": [0, 0, 5]},
                        {"mesh": 0, "scale": [-1, 1, 1]}],
              "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
              "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
              "bufferViews": [{"buffer": 0, "byteLength": 36}], "buffers": [{"byteLength": 36}]}
        js = json.dumps(gl).encode()
        js += b" " * ((-len(js)) % 4)
        glb = b"glTF" + struct.pack("<2I", 2, 12 + 8 + len(js) + 8 + 36) + struct.pack("<2I", len(js), 0x4E4F534A) + js \
            + struct.pack("<2I", 36, 0x004E4942) + pos
        with open(os.path.join(tmp, "h.glb"), "wb") as f:
            f.write(glb)
        models.gltf_to_obj(os.path.join(tmp, "h.glb"), os.path.join(tmp, "h.obj"))
        h = models.triangles(os.path.join(tmp, "h.obj"))
        r = [tuple(round(v, 5) + 0.0 for v in c[0]) for c in h[0]]
        # node 0: (x, y, z) turned about x by 90 (y -> z) then moved to z 5 -> glTF (0,0,5), (1,0,5), (0,0,6); game (x, -z, y)
        check(r == [(0.0, -5.0, 0.0), (1.0, -5.0, 0.0), (0.0, -6.0, 0.0)], f"the turned node's triangle ({r})")
        m = [tuple(round(v, 5) + 0.0 for v in c[0]) for c in h[1]]
        check(m == [(0.0, 0.0, 0.0), (0.0, 0.0, 1.0), (-1.0, 0.0, 0.0)], f"the mirrored node: its winding kept ({m})")
        # a buffer or an image outside the model's folder is refused
        os.mkdir(os.path.join(tmp, "mod"))
        for out in ({"buffers": [{"uri": "../a.gltf", "byteLength": 1}]}, {"images": [{"uri": "%2e%2e/stone.png"}]},
                    {"buffers": [{"uri": os.path.join(tmp, "a.gltf"), "byteLength": 1}]}):
            with open(os.path.join(tmp, "mod", "x.gltf"), "w") as f:
                json.dump(dict({"asset": {"version": "2.0"}}, **out), f)
            try:
                models.gltf_to_obj(os.path.join(tmp, "mod", "x.gltf"), os.path.join(tmp, "x.obj"))
                check(False, f"{out}: read outside the model's folder")
            except ValueError as e:
                check("outside" in str(e), f"{out}: refused ({e})")
    for p in extra:
        with tempfile.TemporaryDirectory() as tmp:
            models.obj_to_gltf(p, os.path.join(tmp, "m.gltf"))
            models.gltf_to_obj(os.path.join(tmp, "m.gltf"), os.path.join(tmp, "m.obj"))
            a, b = models.triangles(p), models.triangles(os.path.join(tmp, "m.obj"))
            check([[c[0] for c in t] for t in a] == [[c[0] for c in t] for t in b], f"{p}: positions through glTF")
            print(f"{p}: {len(a)} triangles through glTF and back")


def main(argv):
    test_textures([a for a in argv[1:] if a.endswith(".mrpt")])
    test_models([a for a in argv[1:] if a.endswith(".obj")])
    print("all checks passed" if fails == 0 else f"{fails} checks failed")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
