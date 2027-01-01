#!/usr/bin/env python3
"""tests/codegen/test_regflow.py: the register flow's branches (tools/codegen/regflow.py), on routines made up here, no game code.

    python3 tests/codegen/test_regflow.py

A branch on a coprocessor's condition (bc0f .. bc2tl) goes to its target as a bne does: what only the target reads is live before it."""
import pathlib
import sys
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / 'tools' / 'codegen'))
import regflow  # noqa: E402

A = 0x100000
TARGET = A + 0x14
A1, S0 = 5, 16
JR_RA, NOP = 0x03e00008, 0
SQ_A1 = 0x7c850000    # sq a1,0(a0): the argument's upper half read
MOVE_V0_S0 = 0x0200102d  # daddu v0,s0,zero: a register outside the ABI read
BNE, BNEL = 0x14c00000, 0x54c00000  # a2,zero
COP = {f'bc{c}{n}': (0x10 + c) << 26 | 8 << 21 | rt << 16 for c in range(3) for rt, n in enumerate(('f', 't', 'fl', 'tl'))}


def routine(branch, delay, at_target):
    """nop; <branch> TARGET; <delay>; jr ra; nop; TARGET: <at_target>; jr ra; nop"""
    ws = [NOP, branch | 3, delay, JR_RA, NOP, at_target, JR_RA, NOP]
    return regflow.Fn([(A + 4 * i, w) for i, w in enumerate(ws)], A, {})


class Branches(unittest.TestCase):
    def test_flow(self):
        for name, w in COP.items():
            same = routine(BNEL if name.endswith('l') else BNE, NOP, NOP)
            self.assertEqual(routine(w, NOP, NOP).succ, same.succ, name)
            self.assertIn(TARGET, same.succ[A + 8])

    def test_register_at_the_target(self):
        for name, w in {'bne': BNE, 'bnel': BNEL, **COP}.items():
            xin, _wr = regflow.analyse({A: routine(w, NOP, MOVE_V0_S0)}, {A})
            self.assertIn(S0, xin[A], name)

    def test_upper_half_at_the_target(self):
        for name, w in {'bne': BNE, 'bnel': BNEL, **COP}.items():
            hin = regflow.wide({A: routine(w, NOP, SQ_A1)})[0]
            got = hin[A]
            self.assertIn(A1, got if isinstance(got, (set, frozenset, list, tuple)) else regflow._regs(got), name)

    def test_likely_delay_slot(self):
        """A likely branch not taken skips its delay slot: a register the slot writes is still the caller's after it."""
        write_s0 = 0x24100001  # addiu s0,zero,1
        for name, w in {'bne': BNE, 'bnel': BNEL, **COP}.items():
            fn = routine(w, write_s0, NOP)
            fn = regflow.Fn(fn.ws[:3] + [(A + 12, MOVE_V0_S0), (A + 16, NOP)] + fn.ws[5:], A, {})
            xin, _wr = regflow.analyse({A: fn}, {A})
            (self.assertIn if name.endswith('l') else self.assertNotIn)(S0, xin[A], name)

    def test_other_coprocessor_words_do_not_branch(self):
        for w in (0x44850000, 0x46000000, 0x48a50000, 0x4a000000, 0x40056000, 0x42000018):  # mtc1, add.s, qmtc2, a vu0 op, mfc0, eret
            self.assertFalse(regflow.is_branch(w), hex(w))


if __name__ == '__main__':
    unittest.main()
