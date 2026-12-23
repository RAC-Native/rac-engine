"""tests/skin/test_make_recipe.py: tools/skin/make_recipe.py on made-up textures (no game data):
    python3 -m unittest tests/skin/test_make_recipe.py
"""
import json
import os
import random
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "skin"))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "cook"))
import make_layers  # noqa: E402
import make_recipe  # noqa: E402
import png  # noqa: E402


def write_png(path, w, h, rgba):
    with open(path, "wb") as f:
        f.write(png.write(w, h, [rgba[y * w * 4:(y + 1) * w * 4] for y in range(h)], 6))


class MakeRecipe(unittest.TestCase):
    def test_layers(self):
        with tempfile.TemporaryDirectory() as d:
            for name in ("layer.png", "mask.png"):
                write_png(os.path.join(d, name), 4, 2, bytes(32))
            args = ["--out", d, "--size", "2x1", "--scale", "2", "--texture", "0123456789ABCDEF",
                    "--mask", "mask.png", "--layer", "layer.png:screen:0.25:2", "--layer", "layer.png"]
            make_layers.main(args)
            with open(os.path.join(d, "skin.json")) as f:
                entry = json.load(f)["textures"]["0123456789abcdef"]
            self.assertEqual(entry["filter"], "bilinear")
            self.assertEqual(entry["overlay"], [{"file": "layer.png", "blend": "screen", "opacity": 0.25, "region": 2},
                                                {"file": "layer.png", "blend": "normal", "opacity": 1}])
            with self.assertRaises(SystemExit):
                make_layers.main(args)

    def test_round_trip_and_json(self):
        rnd = random.Random(5)
        w, h = 13, 7
        orig = bytes(rnd.randrange(256) for _ in range(w * h * 4))
        painted = bytes(rnd.randrange(256) for _ in range(w * h * 4))
        with tempfile.TemporaryDirectory() as d:
            o, p, out = os.path.join(d, "o.png"), os.path.join(d, "p.png"), os.path.join(d, "mod", "skins", "p3")
            write_png(o, w, h, orig)
            write_png(p, w, h, painted)
            self.assertEqual(make_recipe.main(["--texture", "00112233445566AA", "--original", o, "--painted", p, "--out", out,
                                               "--name", "Three", "--slot", "3", "--game", "rac1"]), 0)
            with open(os.path.join(out, "skin.json")) as f:
                skin = json.load(f)
            self.assertEqual(skin["textures"], {"00112233445566aa": {"diff": "00112233445566aa.diff.png"}})
            self.assertEqual((skin["name"], skin["slot_default"], skin["game"], skin["character"]), ("Three", 3, "rac1", "hero"))
            _, _, diff = make_recipe.load_rgba(os.path.join(out, "00112233445566aa.diff.png"))
            self.assertEqual(make_recipe.apply_diff(orig, diff), painted)
            self.assertNotEqual(diff, painted)
            # a second texture keeps the first
            self.assertEqual(make_recipe.main(["--texture", "ffffffffffffffff", "--original", o, "--painted", p, "--out", out]), 0)
            with open(os.path.join(out, "skin.json")) as f:
                self.assertEqual(len(json.load(f)["textures"]), 2)

    def test_regions(self):
        """a recipe by regions: the painter's colour changes found again, nothing of the original kept in the files"""
        rnd = random.Random(7)
        w, h, k = 16, 8, 2
        orig = bytes(x for _ in range(w * h) for x in (rnd.randrange(40, 200), rnd.randrange(40, 200), rnd.randrange(40, 200), 255))
        big = make_recipe.smooth(w, h, orig, k)
        true = {1: [0.2, 0.5, 0.1, 0.05, 0.3, 0.3, 0.3, 0, 0, 0.1, 0.8, 0.1], 2: [0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0]}
        mask, painted = bytearray(), bytearray()
        for i in range(w * k * h * k):
            region = (i % (w * k)) // 8  # 0: left alone, 1 and 2: recoloured, 3: painted anew
            px = big[i * 4:i * 4 + 3]
            mask += bytes((region, 77, 77, 255))
            painted += bytes(make_recipe.matrix_apply(true[region], px) if region in true else px if region == 0 else (i % 251, 9, 8)) + b"\xff"
        with tempfile.TemporaryDirectory() as d:
            o, p, m, out = (os.path.join(d, n) for n in ("o.png", "p.png", "m.png", "s"))
            write_png(o, w, h, orig)
            write_png(p, w * k, h * k, bytes(painted))
            write_png(m, w * k, h * k, bytes(mask))
            args = ["--texture", "2" * 16, "--original", o, "--painted", p, "--out", out]
            self.assertEqual(make_recipe.main(args + ["--mask", m, "--paint", "3"]), 0)
            with open(os.path.join(out, "skin.json")) as f:
                entry = json.load(f)["textures"]["2" * 16]
            self.assertEqual(sorted(os.listdir(out)), sorted(["skin.json", entry["mask"], entry["overlay"]]))
            self.assertEqual((entry["scale"], entry["filter"]), (2, "bilinear"))
            self.assertEqual([r["region"] for r in entry["recolour"]], [1, 2])
            for r in entry["recolour"]:
                for got, want in zip(r["matrix"], true[r["region"]]):
                    self.assertAlmostEqual(got, want, delta=0.03)
            _, _, flat = make_recipe.load_rgba(os.path.join(out, entry["mask"]))
            self.assertEqual({flat[i:i + 4] for i in range(0, len(flat), 4)}, {bytes((r, 0, 0, 255)) for r in range(4)})
            _, _, over = make_recipe.load_rgba(os.path.join(out, entry["overlay"]))
            for i in range(w * k * h * k):
                self.assertEqual(over[i * 4:i * 4 + 4], bytes(painted[i * 4:i * 4 + 4]) if mask[i * 4] == 3 else bytes(4))
            with self.assertRaises(SystemExit):
                make_recipe.main(args + ["--paint", "3"])

    def test_scale(self):
        rnd = random.Random(6)
        orig = bytes(rnd.randrange(256) for _ in range(4 * 3 * 4))
        painted = bytes(rnd.randrange(256) for _ in range(8 * 6 * 4))
        with tempfile.TemporaryDirectory() as d:
            o, p, out = os.path.join(d, "o.png"), os.path.join(d, "p.png"), os.path.join(d, "s")
            write_png(o, 4, 3, orig)
            write_png(p, 8, 6, painted)
            self.assertEqual(make_recipe.main(["--texture", "1" * 16, "--original", o, "--painted", p, "--out", out]), 0)
            with open(os.path.join(out, "skin.json")) as f:
                self.assertEqual(json.load(f)["textures"]["1" * 16]["scale"], 2)
            _, _, diff = make_recipe.load_rgba(os.path.join(out, "1" * 16 + ".diff.png"))
            self.assertEqual(make_recipe.apply_diff(make_recipe.upscale(4, 3, orig, 2), diff), painted)

    def test_refuses(self):
        with tempfile.TemporaryDirectory() as d:
            o, p, q = (os.path.join(d, n) for n in ("o.png", "p.png", "q.png"))
            write_png(o, 2, 2, bytes(16))
            write_png(p, 3, 2, bytes(24))
            write_png(q, 2, 2, bytes(16))
            out = os.path.join(d, "s")
            self.assertEqual(make_recipe.main(["--texture", "0" * 16, "--original", o, "--painted", p, "--out", out]), 1)
            self.assertEqual(make_recipe.main(["--texture", "0" * 16, "--original", o, "--painted", q, "--out", out]), 1)
            with self.assertRaises(SystemExit):
                make_recipe.main(["--texture", "xyz", "--original", o, "--painted", q, "--out", out])


if __name__ == "__main__":
    unittest.main()
