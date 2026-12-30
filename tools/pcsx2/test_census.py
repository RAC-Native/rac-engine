"""Synthetic inputs only. Run beside census.py."""
from pathlib import Path
import re
import struct
import tempfile
import unittest
import zipfile

import census as c


class CensusTests(unittest.TestCase):
    def test_t8(self):
        # Use the GS replica's independent byte-offset table as an oracle.
        source = Path(__file__).resolve().parents[2] / "src/rac/gs/gs_replica.cpp"
        table = source.read_text().split("PIX8[16][16] = {", 1)[1].split("};", 1)[0]
        offsets = list(map(int, re.findall(r"\d+", table)))
        self.assertEqual(len(offsets), 256)
        rows = bytearray(32 * 32)
        blocks = bytearray()
        for by in range(2):
            for bx in range(2):
                block = bytes((x + by*13 + bx*5) % 256 for x in range(256))
                blocks += block
                for i, offset in enumerate(offsets):
                    rows[(by*16 + i//16)*32 + bx*16 + i%16] = block[offset]
        self.assertEqual(c.t8(rows, 32, 32), blocks)
        self.assertEqual(c.t8(rows[:128], 8, 16), rows[:128])

    def test_palette_and_mips(self):
        self.assertEqual(c.digest(b""), "2d06800538d394c2")
        palette = bytearray(1024)
        palette[64:68] = b"abc\x80"
        expected = bytearray(1024)
        expected[32:36] = b"abc\x80"
        mips = [bytes(range(64)), bytes(range(16))]
        t = dict(index=0, width=8, height=8, palette=bytes(palette), mips=mips)
        clut = c.digest(bytes(expected))
        for layout in ("rac1", "rac2"):
            entry, = c.textures.read_mrpt(c.textures.write_mrpt([t], layout))
            self.assertEqual(list(c.candidates(entry)), [
                (0, 0, f"{c.digest(mips[0])}-{clut}-00000cd3"),
                (0, 1, f"{c.digest(b''.join(mips))}-{clut}-00000cd3"),
                (1, 1, f"{c.digest(mips[1])}-{clut}-00000893"),
            ])
        self.assertFalse(list(c.candidates(dict(t, mips=[]))))
        self.assertFalse(list(c.candidates(dict(t, width=7))))

    def test_regions(self):
        raw = bytes((x * 19 + y * 7) % 251 for y in range(128) for x in range(256))
        for w in (17, 25):
            crop = b"".join(raw[y*256+3:y*256+3+w] for y in range(17))
            key = f"{c.digest(crop)}-a-r{w}x17-00001e13"
            self.assertEqual(list(c.glyph_matches(raw, "a", {key})), [(3, 0, key)])
            self.assertFalse(list(c.glyph_matches(raw, "b", {key})))

    def test_filenames(self):
        self.assertEqual(c.normalize("01-00004000"), "1-00000000")
        self.assertEqual(c.normalize("F-0A-R17x17-00001E13"), "f-a-r17x17-00001e13")
        packed = int.from_bytes(struct.pack("<4h", 8, 33, 6, 23), "little")
        self.assertEqual(c.normalize(f"f-r{packed:x}-00001e13"), "f-r25x17-00001e13")
        self.assertIsNone(c.normalize("a-b-00000013-mip2"))
        self.assertIsNone(c.normalize("a-b-00000013.bak"))
        with tempfile.TemporaryDirectory() as tmp:
            archive = Path(tmp) / "DISC.zip"
            with zipfile.ZipFile(archive, "w") as z:
                z.writestr("RePlacements/Sub/1-00000000.DDS", b"")
            self.assertEqual([p.name for p in c.files(archive)], ["1-00000000.DDS"])


if __name__ == "__main__":
    unittest.main()
