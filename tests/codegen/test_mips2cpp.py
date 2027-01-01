#!/usr/bin/env python3
"""tests/codegen/test_mips2cpp.py: the constants tools/codegen/mips2cpp.py folds around a branch's delay slot, on routines made up here,
no game code.

    python3 tests/codegen/test_mips2cpp.py

A branch-likely's slot runs only when it is taken: past it the constants are those before the slot. When the slot is a branch's target
too, what comes next is also reached through it, and only what both ways agree on is known."""
import pathlib
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
TOOLS = pathlib.Path(__file__).resolve().parents[2] / 'tools' / 'codegen'
sys.path.insert(0, str(TOOLS))
import r5900dis  # noqa: E402

A = 0x100000
NOP, JR_RA = 0, 0x03e00008
LI_S0_10, LI_S0_20 = 0x24100010, 0x24100020  # li s0,0x10; li s0,0x20
V0 = 0x26020001  # addiu v0,s0,0x1
BEQL, BNE = 0x50800000, 0x14a00000  # beql a0,zero; bne a1,zero


def cpp(words):
    with tempfile.TemporaryDirectory() as d:
        listing = pathlib.Path(d) / 'f.s'
        listing.write_text(''.join('%08x %08x %s %s\n' % (A + 4 * k, w, *r5900dis.text(w, A + 4 * k)) for k, w in enumerate(words)))
        return subprocess.run([sys.executable, str(TOOLS / 'mips2cpp.py'), str(listing), '--name', 'f', '--uniform'], check=True,
                              capture_output=True, text=True).stdout


class Slots(unittest.TestCase):
    def v0(self, words):
        lines = [x.split('  //')[0].strip() for x in cpp(words).splitlines() if 'addiu v0,s0' in x]
        self.assertEqual(len(lines), 1)
        return lines[0]

    def test_slot_of_its_own(self):  # (not taken: s0 is what it was before the slot)
        self.assertEqual(self.v0([LI_S0_10, BEQL | 3, LI_S0_20, V0, JR_RA, NOP]), 'set32(v0, 0x11u);')

    def test_slot_a_target(self):
        for name, words in {'its own branch': [LI_S0_10, BEQL, LI_S0_20, V0, JR_RA, NOP],
                            'another': [BNE | 3, NOP, LI_S0_10, BEQL | 3, LI_S0_20, V0, NOP, JR_RA, NOP]}.items():
            self.assertEqual(self.v0(words), 'set32(v0, s0.w() + 0x1);', name)

    def test_slot_a_target_same_constant(self):
        self.assertEqual(self.v0([LI_S0_10, BEQL, LI_S0_10, V0, JR_RA, NOP]), 'set32(v0, 0x11u);')


if __name__ == '__main__':
    unittest.main()
