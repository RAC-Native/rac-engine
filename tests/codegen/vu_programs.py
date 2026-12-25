#!/usr/bin/env python3
"""tests/codegen/vu_programs.py <out.cpp> <form> [<programs>] [<seed>]: made-up VU micro programs, and tools/codegen/vu2cpp.py's C++ of them,
the exact form and the fast one (no game's code). vu_test.cpp runs each beside the VU interpreter.

The forms, each with the interpreter's own rules (CMakeLists.txt): plain, no stall counted; stalls, straight programs whose operands' stalls
vu_timing.py finds; cycles, RAC2's cycle count (vu2cpp.CYCLES).
"""
import os
import random
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "codegen"))
import vu2cpp  # noqa: E402
import vu2cpp_fast  # noqa: E402
import vu_timing  # noqa: E402

SIZE = 2048  # (VU1's micro memory, in instructions)
NOP_UP, NOP_LOW = 0x2ff, 0x8000033c
MAX_AGAIN = False  # MAXbc / MINIbc into the broadcast register: its lane read again until the interpreter is fixed
EBIT, LOI = 1 << 30, 1 << 31
LINK, COUNT = 14, 15  # (the integer registers no random instruction writes: a call's link, a loop's count)
SPECIAL2 = [*range(0, 0x1f), *range(0x20, 0x2b), 0x2c, 0x2d]  # (upper, but for CLIP, OPMULA and NOP)


def low2(op, dest, it, is_, imm=0):
    return op << 25 | dest << 21 | it << 16 | is_ << 11 | imm & 0x7ff


def low1(fn, dest, it, is_, id_):
    return 1 << 31 | dest << 21 | it << 16 | is_ << 11 | id_ << 6 | fn


def lows(op, dest, ft, fs):
    return 1 << 31 | dest << 21 | ft << 16 | fs << 11 | (op >> 2) << 6 | 0x3c | op & 3


class Program:
    def __init__(self, rnd, straight):
        self.rnd, self.w = rnd, []
        self.status = 0 if straight else 1  # (vu_timing.py leaves out that a DIV sets the status flags too: none read in its programs)
        # a few registers most of the time, so that instructions wait for each other
        self.near = [rnd.randrange(32) for _ in range(5)]
        self.fix = []
        self.part(rnd.randrange(15, 40), straight)
        if not straight:
            self.low(low2(0x08, 0, COUNT, 0, rnd.randrange(1, 5)))  # iaddiu vi15,vi0,n
            top = len(self.w)
            self.part(rnd.randrange(8, 25), False)
            self.low(low1(0x32, 0, COUNT, COUNT, 31))  # iaddi vi15,vi15,-1
            self.any()
            self.low(low2(0x2d, 0, 0, COUNT, top - len(self.w) - 1))  # ibgtz vi15,top
            self.any()
            call = len(self.w)
            self.low(0)
            self.any()
            self.part(rnd.randrange(8, 25), False)
        self.w.append((self.lower(), self.upper() | EBIT))
        self.any()
        if not straight:
            sub = len(self.w)
            self.w[call] = (low2(0x21, 0, LINK, 0, sub - call - 1), self.w[call][1])  # bal vi14,sub
            self.part(rnd.randrange(3, 12), False)
            self.low(low2(0x24, 0, 0, LINK))  # jr vi14
            self.any()

    def any(self):
        up = self.upper()
        if self.rnd.random() < 0.04:
            self.w.append((struct.unpack("<I", struct.pack("<f", self.rnd.uniform(-9, 9)))[0], up | LOI))
        else:
            self.w.append((self.lower(), up))

    def low(self, l):
        self.w.append((l, self.upper()))

    def part(self, n, straight):
        """n instructions; the branches in it go forward, no further than its end"""
        end = len(self.w) + n
        while len(self.w) < end:
            left = end - len(self.w)
            if straight or left < 4 or self.rnd.random() > 0.14:
                self.any()
                continue
            op = self.rnd.choice((0x20, 0x28, 0x29, 0x2c, 0x2d, 0x2e, 0x2f))
            if self.rnd.random() < 0.5:  # (right after a write of the register it tests: the hazard)
                r = self.vi()
                self.low(low1(0x32, 0, r, self.vi(), self.rnd.randrange(32)))
                left -= 1
            else:
                r = self.vi()
            self.low(low2(op, 0, self.vi() if op in (0x28, 0x29) else 0, r if op != 0x20 else 0, self.rnd.randrange(1, left)))
            self.any()

    def vf(self):
        return self.rnd.choice(self.near) if self.rnd.random() < 0.6 else self.rnd.randrange(32)

    def vi(self):
        return self.rnd.randrange(LINK)

    def upper(self):
        rnd = self.rnd
        if rnd.random() < 0.15:
            return NOP_UP
        dest, ft, fs, fd = rnd.randrange(1, 16), self.vf(), self.vf(), self.vf()
        fn = rnd.randrange(0x40)
        if fn >= 0x30:
            fn = rnd.choice(SPECIAL2 + [0x1f, 0x2e, 0x1f, 0x2e])
            if fn in (0x1f, 0x2e):  # CLIP, OPMULA
                dest = 14
            return dest << 21 | ft << 16 | fs << 11 | (fn >> 2) << 6 | 0x3c | fn & 3
        if 0x10 <= fn < 0x18 and fd == ft and not MAX_AGAIN:
            fd = (fd + 1) % 32
        return (14 if fn == 0x2e else dest) << 21 | ft << 16 | fs << 11 | fd << 6 | fn

    def lower(self):
        rnd = self.rnd
        dest, ft, fs, it, is_, imm = rnd.randrange(1, 16), self.vf(), self.vf(), self.vi(), self.vi(), rnd.randrange(-1024, 1024)
        k = rnd.randrange(20)
        if k < 2:
            return NOP_LOW
        if k < 4:  # MOVE, MR32
            return lows(rnd.choice((0x30, 0x31)), dest, ft, fs)
        if k < 6:  # LQ / SQ, or by a register that steps
            return rnd.choice((low2(0, dest, ft, is_, imm), low2(1, dest, it, fs, imm), lows(0x34, dest, ft, is_), lows(0x36, dest, ft, is_),
                               lows(0x35, dest, it, fs), lows(0x37, dest, it, fs)))
        if k < 7:  # ILW / ISW / ILWR / ISWR
            one = 1 << rnd.randrange(4)
            return rnd.choice((low2(4, one, it, is_, imm), low2(5, dest, it, is_, imm), lows(0x3e, one, it, is_), lows(0x3f, dest, it, is_)))
        if k < 9:
            return rnd.choice((low1(rnd.choice((0x30, 0x31, 0x34, 0x35)), 0, it, is_, self.vi()), low1(0x32, 0, it, is_, rnd.randrange(32)),
                               low2(rnd.choice((8, 9)), rnd.randrange(16), it, is_, imm)))
        if k < 11:  # MTIR, MFIR
            return rnd.choice((lows(0x3c, rnd.randrange(4), it, fs), lows(0x3d, dest, ft, is_)))
        if k < 14:  # DIV, SQRT, RSQRT, WAITQ
            return lows(rnd.choice((0x38, 0x38, 0x39, 0x3a, 0x3b)), rnd.randrange(16), ft, fs)
        if k < 17:  # the flags
            op, mask = rnd.choice((0x10, 0x11, 0x12, 0x13, 0x18, 0x1a, 0x1b, 0x1c) + (0x14, 0x15, 0x16, 0x17) * self.status), rnd.randrange(1 << 24)
            if op in (0x18, 0x1a, 0x1b, 0x1c):
                return low2(op, 0, it, is_)
            if op >= 0x14:  # (12 bits, the top one apart)
                return op << 25 | (mask & 1) << 21 | it << 16 | mask >> 1 & 0x7ff
            return op << 25 | mask
        # (no RNEXT, MFP, WAITP nor EFU op: their helpers are the game's, not vu_native.h's)
        if k < 19:  # the random numbers
            return rnd.choice((lows(0x41, dest, ft, 0), lows(0x42, rnd.randrange(4), 0, fs), lows(0x43, rnd.randrange(4), 0, fs)))
        return rnd.choice((lows(0x6c, 0, 0, is_), lows(0x68, 0, it, 0)))  # XGKICK, XTOP


def main():
    out, form = sys.argv[1], sys.argv[2]
    count, seed = int(sys.argv[3]) if sys.argv[3:] else 40, int(sys.argv[4]) if sys.argv[4:] else 1
    vu2cpp.TGT_MASK = SIZE - 1
    vu2cpp.CYCLES = form == "cycles"
    if form == "plain":
        vu_timing.bubbles = lambda *_: {}
    text = ["// made by tests/codegen/vu_programs.py", '#include "vu_test.h"', "namespace RAC_PS2_NS {"]
    table = []
    log, sys.stderr = sys.stderr, open(os.devnull, "w")  # (the fast form says its blocks)
    for n in range(count):
        words = Program(random.Random(seed * 100000 + n), form == "stalls").w
        mem = b"".join(struct.pack("<II", lo, up) for lo, up in words).ljust(SIZE * 8, b"\0")
        last = len(words) - 1
        text += [vu2cpp.gen(mem, 0, last, "v%d_step" % n, [0]),
                 vu2cpp_fast.gen_fast(mem, 0, last, "v%d_fast" % n, [0], "v%d_step" % n, False, SIZE),
                 vu2cpp_fast.gen_fast(mem, 0, last, "v%d_fast0" % n, [0], "v%d_step" % n, True, SIZE),  # (VU0's: a stop at each jump back)
                 "static const std::uint64_t v%d_words[] = {%s};" % (n, ",".join("0x%xu" % (up << 32 | lo) for lo, up in words))]
        table.append("{&v%d_step, &v%d_fast, &v%d_fast0, v%d_words, %d}" % (n, n, n, n, len(words)))
    sys.stderr = log
    text += ["const VuProgram kVuPrograms[] = {%s};" % ", ".join(table), "const std::size_t kVuProgramCount = %d;" % count,
             "const bool kVuStops = %s;" % ("false" if form == "stalls" else "true"),  # (there Q lands on time only where it is read)
             "}  // namespace", ""]
    with open(out, "w") as f:
        f.write("\n".join(text))


if __name__ == "__main__":
    main()
