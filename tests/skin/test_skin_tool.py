"""Skin maker, including a tiny setup texture table. No window or game files."""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "skin"))
import painting
import rac1_textures as textures
import skin_tool


class SkinTool(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.table = self.root / "generated/mrp/moby/level0/textures.mrpt"
        self.table.parent.mkdir(parents=True)
        palette = [0] * 256
        palette[16] = 0x80030201
        palette[8] = 0x40102030
        pixels = bytes([8, 16, 8, 16])
        self.key = textures.decode(2, 2, palette, pixels)[0]
        record = struct.pack("<260I", 7, 2, 2, *palette, 2) + struct.pack("<I4sIB", 4, pixels, 1, 0)
        self.table.write_bytes(struct.pack("<4sII", b"MRPT", 1, 2) + bytes(1040) + record)
        mapping = patch.dict(textures.PARTS["clank"], back=self.key)
        mapping.start()
        self.addCleanup(mapping.stop)
        self.paint = self.root / "paint.png"
        self.paint.write_bytes(painting.encode(2, 2, bytes([10, 55, 74, 255])*4))
        self.args = ["--assets", str(self.root), "--character", "clank"]

    def test_extract(self):
        path = self.root / "source.png"
        skin_tool.main(self.args + ["--original-out", str(path)])
        self.assertEqual(painting.read_png(path.read_bytes()),
                         (2, 2, bytes([1, 2, 3, 255, 48, 32, 16, 127])*2))
        with self.assertRaises(FileExistsError):
            skin_tool.save_original(self.root, "clank", "back", path)
        with self.assertRaisesRegex(ValueError, "missing"):
            textures.original(self.root, "0"*16)
        self.table.write_bytes(b"MRPT")
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            textures.original(self.root, self.key)

    def test_outputs(self):
        mask = self.root / "flat.png"
        ids = bytes([0, 3, 3, 3])
        mask.write_bytes(painting.encode(2, 2, ids, 1))
        mod, recipe, pictures = (self.root / p for p in ("local", "share", "pictures"))
        skin_tool.main(self.args + ["--painted", str(self.paint), "--mask", str(mask),
                                   "--eyes", "#AB12cd", "--name", "Copper", "--author", "Artist",
                                   "--preview", str(pictures), "--mod", str(mod), "--recipe", str(recipe)])
        self.assertEqual(len(list(pictures.glob("*.png"))), 4)
        self.assertTrue((mod / "mod.json").is_file())
        local = mod / "skins/local"
        self.assertEqual((local / (self.key+".png")).read_bytes(), self.paint.read_bytes())
        skin = json.loads((recipe / "skin.json").read_text())
        self.assertEqual((skin["author"], skin["character"], skin["eyes"]), ("Artist", "clank", "#AB12cd"))
        entry = skin["textures"][self.key]
        self.assertEqual(set(entry), {"mask", "recolour"})
        self.assertEqual(set(p.name for p in recipe.iterdir()), {"skin.json", entry["mask"]})
        self.assertEqual((recipe / entry["mask"]).read_bytes(), mask.read_bytes())
        self.assertEqual([r["region"] for r in entry["recolour"]], [3])
        output = painting.read_png((pictures / "back-recipe.png").read_bytes())[2]
        self.assertEqual(output[:4], bytes([1, 2, 3, 255]))
        self.assertEqual(output[7], 127)
        p = painting.preview(self.root, "clank", "back", self.paint)
        with self.assertRaises(FileExistsError):
            painting.export(mod, False, "clank", [p], "Copper", "Artist")
        with self.assertRaises(ValueError):
            painting.export(self.root / "invalid", False, "clank", [p], "Copper", "Artist", "#123")

    def test_masks(self):
        for parts in textures.PARTS.values():
            for part, key in parts.items():
                mask = textures.regions(part, key, 256, 256)
                self.assertEqual(len(mask), 65536)
                self.assertTrue(any(mask))
                self.assertLessEqual(max(mask), 6)
        with self.assertRaisesRegex(ValueError, "flat"):
            painting.custom_mask(self.paint, 2, 2)
        with self.assertRaisesRegex(ValueError, "match"):
            painting.custom_mask(self.paint, 3, 2)
        self.paint.write_bytes(painting.encode(3, 2, bytes(24)))
        p = painting.preview(self.root, "clank", "back", self.paint)
        painting.export(self.root / "odd", True, "clank", [p], "Odd", "Artist")
        with self.assertRaisesRegex(ValueError, "multiple"):
            painting.export(self.root / "odd-recipe", False, "clank", [p], "Odd", "Artist")
        self.assertFalse((self.root / "odd-recipe").exists())

    def test_alpha_and_difference(self):
        src = bytes([255, 0, 0, 0, 0, 0, 255, 255])
        scaled = painting.recipe.smooth(2, 1, src, 2)
        self.assertEqual(scaled[:8], bytes([0, 0, 0, 0, 0, 0, 255, 64]))
        heat, rgb, alpha = painting.compare(src, bytes([255, 0, 0, 0, 0, 6, 255, 235]))
        self.assertEqual((rgb, alpha), (1, 10))
        self.assertEqual(heat, bytes([0, 0, 0, 255, 160, 60, 20, 255]))

    def test_fit_with_clipping(self):
        src = bytes(c for r in range(0, 256, 13) for g in range(0, 256, 23)
                    for b in range(0, 256, 33) for c in (r, g, b, 255))
        mask = bytes([1]) * (len(src)//4)
        matrix = [1.2, -.15, .12, .05, .2, .5, .15, .01, -.2, .3, .7, .02]
        painted = painting.render(src, mask, {1: matrix})
        fit = painting.matrices(src, painted, mask)
        for actual, expected in zip(fit[1], matrix):
            self.assertAlmostEqual(actual, expected, delta=.002)
        self.assertLess(painting.compare(painted, painting.render(src, mask, fit))[1], .01)
