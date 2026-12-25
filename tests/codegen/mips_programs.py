#!/usr/bin/env python3
"""tests/codegen/mips_programs.py <out.cpp> [<programs>] [<seed>]: made-up R5900 programs, and tools/codegen/mips2cpp.py's C++ of them
(no game's code). mips_test.cpp runs both, the words through the interpreter: the same registers and memory at the end.

A program loads every register from IN, does random instructions (branches, delay slots, a loop, calls, constants built and used as
addresses) and stores every register to OUT. k0, k1, s8, sp and gp are the program's own: the work area, OUT, the loop's count.
"""
import os
import random
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "codegen"))
import r5900dis  # noqa: E402

IN, WORK, OUT, CODE, CALLEE = 0x00300000, 0x00310000, 0x00320000, 0x00600000, 0x00500000
GP = WORK + 0x800
LIKELY_SLOTS = False  # a branch-likely's delay slot as another branch's target: a constant too many until mips2cpp.py is fixed
MAX_AGAIN = False  # MAXbc / MINIbc into the broadcast register: the VU's lanes read again until the interpreter is fixed
FREE = [r for r in range(1, 26)]  # (at .. t9: what the random instructions write; ra too, by the calls)
K0, K1, SP, S8, RA = 26, 27, 29, 30, 31
FLOATS, RAW = range(0, 16), range(20, 32)  # ordinary numbers; any bits (moved, never added)


def r(rs, rt, rd, sa, fn, op=0):
    return op << 26 | rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn


def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | imm & 0xffff


class Program:
    def __init__(self, rnd):
        self.rnd, self.w, self.ra = rnd, [], 1
        self.starts = set()  # where a branch may land (not inside an address being built)
        self.fix = []  # (index, distance: a branch's target, set when the words after it are there)
        w = self.w
        w.append(i(0x0f, 0, K0, IN >> 16))
        for k in range(32):
            w.append(i(0x31, K0, k, 0x200 + 4 * k))
        for k in range(1, 32):
            w.append(i(0x36, K0, k, 0x300 + 16 * k))
        w += [i(0x0f, 0, K1, OUT >> 16), i(0x3f, K1, RA, 0xff8), r(0, 0, RA, 0, 0x2d), i(9, 0, S8, 0)]
        w += [i(0x37, K0, 1, 0x10), r(1, 0, 0, 0, 0x11), i(0x37, K0, 1, 0x18), r(1, 0, 0, 0, 0x13)]  # HI, LO, and pipeline 1's
        w += [i(0x37, K0, 1, 0x20), r(1, 0, 0, 0, 0x11, 0x1c), i(0x37, K0, 1, 0x28), r(1, 0, 0, 0, 0x13, 0x1c)]
        w += [r(1, 0x19, 0, 0, 0, 1)]  # MTSAH
        w += [r(0x10, 1, 0, 0, 0x18, 0x11), r(0x10, 1, 0, 0, 0x32, 0x11)]  # ACC, the condition
        for k in FREE:
            w.append(i(0x1e, K0, k, 0x100 * 5 + 16 * k))  # (0x500 on: the GPRs whole)
        w.append(i(0x0f, 0, K0, WORK >> 16))
        for part in range(3):
            self.random_part(rnd.randrange(20, 50))
            top = len(w)
            if part == 1:
                w.append(i(9, 0, S8, rnd.randrange(1, 4)))
                top = len(w)
                self.random_part(rnd.randrange(10, 30))
                # (its count in the delay slot: a branch over it leaves the loop)
                w += [i(rnd.choice((7, 0x17)), S8, 0, top - len(w) - 1), i(9, S8, S8, -1)]
        end = len(w) + 1
        self.starts |= {end, end - 1}
        w += [0, 0]
        for at, distance in self.fix:
            w[at] |= min(x for x in self.starts if x >= min(at + distance, end)) - at - 1 & 0xffff
        # the condition as a number, then everything out
        w += [i(0x3f, K1, 1, 0x7f0), i(9, 0, 1, 1), 0x45010002, 0, i(9, 0, 1, 0), i(0x3f, K1, 1, 0x7f8), i(0x37, K1, 1, 0x7f0)]
        for k in range(1, 32):
            if k not in (K0, K1, SP, RA):
                w.append(i(0x1f, K1, k, 16 * k))
        w.append(i(0x1f, K1, RA, 16 * RA))
        for k in range(32):
            w.append(i(0x39, K1, k, 0x200 + 4 * k))
        w += [r(0x10, 0, 0, 16, 0x1c, 0x11), i(0x39, K1, 16, 0x2a0)]
        w += [r(0, 0, 1, 0, 0x10), i(0x3f, K1, 1, 0x280), r(0, 0, 1, 0, 0x12), i(0x3f, K1, 1, 0x288)]
        w += [r(0, 0, 1, 0, 0x10, 0x1c), i(0x3f, K1, 1, 0x290), r(0, 0, 1, 0, 0x12, 0x1c), i(0x3f, K1, 1, 0x298)]
        for k in range(32):
            w.append(i(0x3e, K1, k, 0x300 + 16 * k))
        w += [i(0x37, K1, RA, 0xff8), r(RA, 0, 0, 0, 8), 0]

    def random_part(self, n):
        k = 0
        while k < n:
            x = self.rnd.random()
            self.starts.add(len(self.w))
            if x < 0.14:
                self.branch()
            elif x < 0.17:
                self.ra = 0  # (not in the slot: the generated C++ writes ra after it, the hardware before, and no compiler reads it there)
                self.w += [3 << 26 | CALLEE >> 2, self.plain()]
                self.ra = 1
            elif x < 0.25:
                self.constant()
            else:
                self.w.append(self.plain())
            k += 1

    def g(self):
        return self.rnd.choice(FREE)

    def s(self):  # a source: $zero and the constants' registers too
        return self.rnd.choice(FREE + [0, K0, K1, S8] + [RA] * self.ra)

    def branch(self):
        rnd, s, t = self.rnd, self.s(), self.s()
        if rnd.random() < 0.3:
            t = s
        word = rnd.choice((i(4, s, t, 0), i(5, s, t, 0), i(6, s, 0, 0), i(7, s, 0, 0), i(1, s, 0, 0), i(1, s, 1, 0),
                           i(0x14, s, t, 0), i(0x15, s, t, 0), i(0x16, s, 0, 0), i(0x17, s, 0, 0), i(1, s, 2, 0), i(1, s, 3, 0),
                           0x45000000, 0x45010000, 0x45020000, 0x45030000, i(4, 0, 0, 0)))
        if LIKELY_SLOTS or not (word >> 26 in (0x14, 0x15, 0x16, 0x17) or word >> 26 == 1 and word >> 17 & 1 or word >> 17 == 0x45020000 >> 17):
            self.starts.add(len(self.w) + 1)
        self.fix.append((len(self.w), rnd.randrange(1, 12)))  # (1: its own delay slot)
        self.w += [word, self.plain()]

    def constant(self):
        """lui / ori / addiu, moved, and used as an address: what the generator folds"""
        rnd, a, b = self.rnd, self.g(), self.g()
        at = rnd.randrange(0, 0x7c0) & ~15
        self.w.append(i(0x0f, 0, a, WORK >> 16))
        k = rnd.randrange(5)
        if k == 0:
            self.w += [i(0x0d, a, b, at), self.memory(b, rnd.randrange(-at if at < 0x100 else -0x100, 0x100) & ~15)]
        elif k == 1:
            self.w += [i(9, a, a, at), r(a, 0, b, 0, rnd.choice((0x25, 0x2d))), self.memory(b, 0)]
        elif k == 2:
            self.w += [i(0x0f, 0, a, rnd.randrange(65536)), i(0x0d, a, a, rnd.randrange(65536)), i(9, a, b, rnd.randrange(65536))]
        elif k == 3:
            self.w += [i(9, 0, b, rnd.randrange(65536)), i(0x0d, b, a, rnd.randrange(65536)), i(8, a, a, rnd.randrange(65536))]
        else:  # (written on one way only: no constant any more)
            self.w += [i(9, a, b, 16), r(self.s(), self.s(), b, 0, rnd.choice((0x0a, 0x0b))), i(0x0c, b, b, 0x7f0),
                       r(b, K0, b, 0, 0x21), self.memory(b, 0)]

    def memory(self, base=None, at=None):
        rnd = self.rnd
        if base is None:
            base, at = rnd.choice(((K0, rnd.randrange(0x800) & ~15), (28, (rnd.randrange(0x800) & ~15) - 0x800)))
        kind = rnd.randrange(5)
        if kind == 0:  # unaligned halves
            return i(rnd.choice((0x22, 0x26, 0x2a, 0x2e, 0x1a, 0x1b, 0x2c, 0x2d)), base, self.g(), at + rnd.randrange(16))
        if kind == 1:
            return i(rnd.choice((0x31, 0x39)), base, rnd.choice(RAW), at + 4 * rnd.randrange(4))
        if kind == 2:
            return i(rnd.choice((0x36, 0x3e)), base, rnd.randrange(32), at)
        op, size = rnd.choice(((0x20, 1), (0x21, 2), (0x23, 4), (0x24, 1), (0x25, 2), (0x27, 4), (0x37, 8), (0x1e, 1),
                               (0x28, 1), (0x29, 2), (0x2b, 4), (0x3f, 8), (0x1f, 1)))
        return i(op, base, self.g(), at + size * rnd.randrange(16 // size))

    def plain(self):
        rnd, s, t, d, sa = self.rnd, self.s(), self.s(), self.g(), self.rnd.randrange(32)
        x = rnd.randrange(100)
        if x < 25:
            fn = rnd.choice((0, 2, 3, 0x38, 0x3a, 0x3b, 0x3c, 0x3e, 0x3f, 4, 6, 7, 0x14, 0x16, 0x17, 0x0a, 0x0b, 0x20, 0x21, 0x22, 0x23,
                             0x24, 0x25, 0x26, 0x27, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f))
            return r(0, t, d, sa, fn) if fn in (0, 2, 3, 0x38, 0x3a, 0x3b, 0x3c, 0x3e, 0x3f) else r(s, t, d, 0, fn)
        if x < 37:
            return i(rnd.choice((8, 9, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x18, 0x19)), s, d, rnd.choice((0, 1, -1, 0x7fff, -0x8000, rnd.randrange(65536))))
        if x < 47:  # HI and LO, both pipelines
            k = rnd.randrange(8)
            if k < 2:
                return r(s, t, rnd.choice((0, d)), 0, rnd.choice((0x18, 0x19)), rnd.choice((0, 0x1c)))
            if k < 4:
                return r(s, t, 0, 0, rnd.choice((0x1a, 0x1b)), rnd.choice((0, 0x1c)))
            if k < 6:
                return r(s, t, rnd.choice((0, d)), 0, rnd.choice((0, 1, 0x20, 0x21)), 0x1c)
            if k == 6:
                return r(0, 0, d, 0, rnd.choice((0x10, 0x12)), rnd.choice((0, 0x1c)))
            return r(s, 0, 0, 0, rnd.choice((0x11, 0x13)), rnd.choice((0, 0x1c)))
        if x < 65:  # MMI
            k = rnd.randrange(4)
            if k == 0:
                return r(0, t, d, sa & (15 if (fn := rnd.choice((0x36, 0x37, 0x3c, 0x3e, 0x3f))) < 0x3c else 31), fn, 0x1c)
            if k == 1 and rnd.random() < 0.5:
                return rnd.choice((r(s, 0, d, 0, 4, 0x1c), i(1, s, 0x18, rnd.randrange(16)), i(1, s, 0x19, rnd.randrange(8))))
            fn, sa = rnd.choice(((8, 0), (8, 1), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8), (8, 9), (8, 0x12), (8, 0x13), (8, 0x14), (8, 0x16), (8, 0x17),
                                 (8, 0x19), (8, 0x1a), (8, 0x1b), (8, 0x1e), (9, 0x0e), (9, 0x12), (9, 0x13), (9, 0x1c), (9, 0x1e), (9, 0x1f),
                                 (0x28, 1), (0x28, 2), (0x28, 3), (0x28, 5), (0x28, 7), (0x28, 0x10), (0x28, 0x12), (0x28, 0x16), (0x28, 0x18),
                                 (0x28, 0x1a), (0x28, 0x1b), (0x29, 0x0c), (0x29, 0x0e), (0x29, 0x12), (0x29, 0x13), (0x29, 0x1a), (0x29, 0x1b),
                                 (0x30, 0), (0x30, 1), (0x30, 4)))
            if fn == 0x30 or (fn, sa) in ((8, 0x1e), (9, 0x1e), (9, 0x1f), (0x28, 1), (0x28, 5), (0x29, 0x1a), (0x29, 0x1b)):
                s = 0
            if fn == 0x30:
                t = 0
            return r(s, t, d, sa, fn, 0x1c)
        if x < 80:  # the FPU
            a, b, c = rnd.choice(FLOATS), rnd.choice(FLOATS), rnd.choice(FLOATS)
            k = rnd.randrange(10)
            if k == 0:
                return rnd.choice((r(0, d, rnd.randrange(32), 0, 0, 0x11), r(4, s, rnd.choice(RAW), 0, 0, 0x11)))
            if k == 1:
                return rnd.choice((r(0x14, 0, rnd.choice(RAW), a, 0x20, 0x11), r(0x10, 0, b, rnd.choice(RAW), 0x24, 0x11)))
            # (no SQRT.S: toward zero in the generated C++, to nearest in the interpreter, docs/shared-math.md)
            fn = rnd.choice((0, 1, 2, 3, 5, 6, 7, 0x18, 0x19, 0x1a, 0x1c, 0x1d, 0x1e, 0x1f, 0x28, 0x29, 0x32, 0x34, 0x36))
            return r(0x10, 0 if fn in (5, 6, 7) else b, c, 0 if fn >= 0x30 or fn in (0x18, 0x19, 0x1a, 0x1e, 0x1f) else a, fn, 0x11)
        if x < 88:  # VU0's macro mode: the FMACs and the moves to and from its registers
            m, a, b, c = rnd.randrange(1, 16), rnd.randrange(32), rnd.randrange(32), rnd.randrange(32)
            k = rnd.randrange(4)
            if k == 0:
                return rnd.choice((r(1, d, a, 0, 0, 0x12), r(5, s, a, 0, 0, 0x12)))
            fn = rnd.choice(list(range(0, 0x1c)) + [0x1d, 0x1f, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2f] + [0x3c])
            if fn == 0x3c:  # to ACC, and the ones of one operand
                op = rnd.choice(list(range(0, 0x18)) + [0x18, 0x1d, 0x28, 0x29, 0x2a, 0x2c, 0x2d, 0x30, 0x31])
                return 0x12 << 26 | 1 << 25 | m << 21 | a << 16 | b << 11 | (op >> 2) << 6 | 0x3c | op & 3
            if 0x10 <= fn < 0x18 and c == a and not MAX_AGAIN:
                c = (c + 1) % 32
            return 0x12 << 26 | 1 << 25 | m << 21 | a << 16 | b << 11 | c << 6 | fn
        return self.memory()


def main():
    out, count, seed = sys.argv[1], int(sys.argv[2]) if sys.argv[2:] else 40, int(sys.argv[3]) if sys.argv[3:] else 1
    gen = os.path.join(os.path.dirname(os.path.abspath(r5900dis.__file__)), "mips2cpp.py")
    text = ["// made by tests/codegen/mips_programs.py", '#include "mips_test.h"', "namespace RAC_PS2_NS {", "using namespace eer;"]
    table = []
    with tempfile.TemporaryDirectory() as d:
        glue = os.path.join(d, "glue.txt")
        with open(glue, "w") as f:
            f.write("0x%08x: callee(a0, a1, v0, v1, t0);\n" % CALLEE)
        jobs = []
        for n in range(count):
            base = CODE + n * 0x2000
            words = Program(random.Random(seed * 100000 + n)).w
            listing = os.path.join(d, "%d.s" % n)
            with open(listing, "w") as f:
                for k, w in enumerate(words):
                    f.write("%08x %08x %s %s\n" % (base + 4 * k, w, *r5900dis.text(w, base + 4 * k)))
            jobs.append((n, words, listing))
        done = []
        for at in range(0, count, 4):
            running = [subprocess.Popen([sys.executable, gen, x[2], "--name", "p%d_tr" % x[0], "--uniform", "--callees", glue, "--gp", hex(GP)],
                                        stdout=subprocess.PIPE, text=True) for x in jobs[at:at + 4]]
            done += [(p.communicate()[0], p.returncode) for p in running]
        for (n, words, _), (code, rc) in zip(jobs, done):
            if rc != 0:
                sys.exit("mips2cpp.py: program %d of seed %d: exit %d" % (n, seed, rc))
            text += [code, "static const std::uint32_t p%d_words[] = {%s};" % (n, ",".join("0x%xu" % w for w in words))]
            table.append("{&p%d_tr, p%d_words, sizeof p%d_words / 4}" % (n, n, n))
    text += ["const Program kPrograms[] = {%s};" % ", ".join(table), "const std::size_t kProgramCount = %d;" % count, "}  // namespace", ""]
    with open(out, "w") as f:
        f.write("\n".join(text))


if __name__ == "__main__":
    main()
