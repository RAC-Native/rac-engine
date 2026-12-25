#!/usr/bin/env python3
"""tests/codegen/test_codegen_shapes.py: tools/checks/codegen_shapes.py on code made up here (no game's), as a file, in a WAD LZ stream
and in an ELF.

    python3 tests/codegen/test_codegen_shapes.py
"""
import contextlib
import io
import pathlib
import random
import struct
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ENGINE = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ENGINE / "tools" / "checks"), str(ENGINE / "tools" / "cook")]
import codegen_shapes as shapes  # noqa: E402
import rac3_gameplay  # noqa: E402

JR_RA = 0x03e00008
ADDU = 0x00851021  # addu v0,a0,a1
LUI_S0, LW_V0, LI_S0 = 0x3c100030, 0x8e020010, 0x24100020  # lui s0,0x30; lw v0,0x10(s0); li s0,0x20
BNE, BEQL = 0x14a00000, 0x50800000  # bne a1,zero; beql a0,zero
VMAXZ = 0x12 << 26 | 1 << 25 | 0x12  # vmaxz
NOP_UP, NOP_LOW = 0x2ff, 0x8000033c
DIV, FSAND = 0x80000000 | 0x0e << 6 | 0x3c, 0x16 << 25 | 1 << 16 | 0x7ff


def vmaxz(dest, fd, fs, ft):
    return VMAXZ | dest << 21 | ft << 16 | fs << 11 | fd << 6


def ee(*body):
    """a few functions, `body` in the third"""
    plain = [ADDU] * 30 + [JR_RA, 0]
    return struct.pack("<%dI" % (len(body) + 32 * 6 + 32), *plain * 2, *[ADDU] * 30, *body, JR_RA, 0, *plain * 4)


def vu(*pairs):
    pairs = [(NOP_LOW, NOP_UP)] * 8 + list(pairs) + [(NOP_LOW, NOP_UP)] * 8
    return b"".join(struct.pack("<II", *p) for p in pairs)


class Shapes(unittest.TestCase):
    def found(self, data, base=None):
        with tempfile.TemporaryDirectory() as d:
            path = pathlib.Path(d) / "f"
            path.write_bytes(data)
            finds, _ = shapes.scan(str(path), base, 1)
            shapes.g_file.close()  # (Windows doesn't delete a file that is open)
        return [(shape, at) for shape, at, _, _ in finds]

    def test_likely(self):
        at = "0x%08x" % (0x100000 + 4 * (64 + 30 + 3))
        # (the slot is where the bne goes: there s0 is not the lui's)
        self.assertEqual(self.found(ee(BNE | 3, 0, LUI_S0, BEQL | 4, LI_S0, LW_V0, ADDU, ADDU), 0x100000), [("likely, matters", at)])
        self.assertEqual(self.found(ee(BNE | 3, 0, LUI_S0, BEQL | 4, LI_S0, ADDU, ADDU, ADDU), 0x100000), [("likely", at)])
        self.assertEqual(self.found(ee(BNE | 4, 0, LUI_S0, BEQL | 4, LI_S0, LW_V0, ADDU, ADDU)), [])

    def test_table(self):  # (words that read as branches, before the function: they go nowhere)
        start, table = 0x27bdfff0, BNE | 41  # addiu sp,sp,-0x10
        body = [LUI_S0, BEQL | 4, LI_S0, LW_V0, ADDU, ADDU]
        code = ee(table, *[ADDU] * 30, JR_RA, 0, start, *[ADDU] * 6, *body)
        self.assertEqual(self.found(code), [])
        self.assertEqual([x[0] for x in self.found(code.replace(struct.pack("<I", start), struct.pack("<I", ADDU)))], ["likely, matters"])

    def test_minmax(self):
        at = "0x%x in the file" % (4 * 94)
        self.assertEqual(self.found(ee(vmaxz(3, 12, 20, 12))), [("minmax ee", at)])
        for other in (vmaxz(3, 12, 20, 11), vmaxz(14, 12, 20, 12), vmaxz(1, 12, 20, 12), vmaxz(3, 0, 20, 0)):  # (another register, none after z, not z)
            self.assertEqual(self.found(ee(other)), [])
        self.assertEqual(self.found(vu((NOP_LOW, vmaxz(3, 12, 20, 12) & 0x01ffffff))), [("minmax vu", "0x40 in the file")])

    def test_divflag(self):
        nop = (NOP_LOW, NOP_UP)
        self.assertEqual(self.found(vu((DIV, NOP_UP), nop, nop, nop, (FSAND, NOP_UP))), [("divflag vu", "0x40 in the file")])
        self.assertEqual(self.found(vu((DIV, NOP_UP), nop, nop, nop, nop, (FSAND, NOP_UP))), [])
        self.assertEqual(self.found(vu((DIV, NOP_UP), (FSAND & ~0xc30, NOP_UP))), [])  # (the FMACs' flags alone)

    def test_where(self):
        code = ee(vmaxz(3, 12, 20, 12))
        noise = random.Random(1).randbytes(5000)
        packed = rac3_gameplay.wad_compress(code + bytes(20000))
        self.assertEqual(self.found(noise + packed + noise), [("minmax ee", "0x1388+0x%x" % (4 * 94))])
        self.assertEqual(self.found(noise + packed[:-3]), [])  # (cut)
        elf = b"\x7fELF\x01\x01\x01".ljust(16, b"\0") + struct.pack("<HHIIIIIHHHHHH", 2, 8, 1, 0, 52, 0, 0, 52, 32, 1, 0, 0, 0)
        elf += struct.pack("<8I", 1, 84, 0x200000, 0x200000, len(code), len(code), 5, 4) + code
        self.assertEqual(self.found(elf), [("minmax ee", "0x%08x" % (0x200000 + 4 * 94))])

    def test_code(self):
        code = ee(BNE | 3, 0, LUI_S0, BEQL | 4, LI_S0, LW_V0, ADDU, ADDU)
        packed = b"\1" * 16 + rac3_gameplay.wad_compress(code + bytes(20000)) + vu((DIV, NOP_UP), (FSAND, NOP_UP))
        with tempfile.TemporaryDirectory() as d:
            path = pathlib.Path(d) / "f"
            path.write_bytes(packed)
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                shapes.show(str(path), None, ["0x10+0x%x" % (4 * 97), "0x%x" % (len(packed) - 8 * 10)])
            shapes.g_file.close()
        lines = said.getvalue().splitlines()
        at = next(k for k, x in enumerate(lines) if x.startswith(">"))
        self.assertIn("beql", lines[at])
        self.assertTrue(lines[at + 1].startswith("  :") and "li " in lines[at + 1])
        self.assertIn("lw         v0,0x10(s0)", lines[at + 2])
        self.assertIn("0x300010", lines[at + 3])
        self.assertIn("s0.w() + 0x10", lines[at + 4])
        self.assertIn("vdiv", next(x for x in lines[at + 5:] if x.startswith(">")))

    def test_unwad(self):
        rnd = random.Random(2)
        for n in range(40):
            data = bytes(rnd.randrange(4 if rnd.random() < 0.7 else 256) for _ in range(rnd.randrange(20, 30000)))
            packed = rac3_gameplay.wad_compress(data, lz=n % 4 != 0)
            self.assertEqual(shapes.unwad(b"xx" + packed + b"yy", 2), data)


if __name__ == "__main__":
    unittest.main()
