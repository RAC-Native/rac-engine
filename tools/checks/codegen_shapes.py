#!/usr/bin/env python3
"""tools/checks/codegen_shapes.py: where a game's code has the shapes a bug of the translators or of the VU interpreter depends on.

    python3 tools/checks/codegen_shapes.py <disc.iso | boot ELF | unpacked image>... [--base 0x100000] [--all] [--jobs N]
    python3 tools/checks/codegen_shapes.py <file> [--base 0x100000] --code <address, as printed>...    (the code around)

Read only: nothing is written, and the game's code is not printed but for the instructions found (and with --code: for
reading here, never to be committed). It reads the file as it is and every WAD LZ
stream in it, and looks for EE code (near a `jr ra`, all of it decodes) and VU micro code (runs of whole instructions). The shapes:

  likely   a branch-likely whose delay slot is another branch's target: mips2cpp.py kept the constants known before it. `matters`:
           an instruction after it is translated otherwise by the fixed rule (else the shape is there and nothing reads such a constant)
  minmax   MAXx .. MINIw with the destination the broadcast register, and a lane written after that one: the interpreter and the EE's macro
           mode (vu_cop2.h) read it again; the VU programs ported by vu2cpp.py do not. `ee` or `vu`: whose code it is
  divflag  a VU's DIV, SQRT or RSQRT, and among the next 4 instructions FSEQ, FSOR, or FSAND of a flag it sets: vu_timing.py leaves out that it does

The same code in several levels is one line, with how many times it is there; --all prints every place. An address is the file's offset, or
<stream's offset>+<offset unpacked>; an ELF's segments and a file read with --base (RAC3's and Deadlocked's assets/dumps/*.bin: 0x100000)
have the game's own. What it leaves out: a delay slot reached by a `j` or a jump table, a VU program with no NOP in it.
"""
import argparse
import bisect
import mmap
import multiprocessing
import os
import struct
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "codegen"))
import mips2cpp  # noqa: E402
import r5900dis  # noqa: E402
import regflow  # noqa: E402

JR_RA = b"\x08\x00\xe0\x03"
VU_NOPS = (b"\x3c\x03\x00\x80", b"\xff\x02\x00\x00")  # (the lower word's, MOVE.none; the upper's)
WAD_HALF = 0x2000
NEAR = 0x8000  # (bytes from a `jr ra`: a function's length, more or less)
SHAPES = ("likely, matters", "likely", "minmax ee", "minmax vu", "divflag vu")


def unwad(b, at):
    """The WAD LZ stream at `at`, unpacked (rac3_gameplay.py's wad_decompress, the scratchpad's halves left out), or None: not one."""
    total = struct.unpack_from("<I", b, at + 3)[0]
    if not 0x18 < total <= min(1 << 26, len(b) - at):
        return None
    b = b[at:at + total] + bytes(4)
    out, p, after_literals = bytearray(), 0x10, False
    if b[p] > 0x11:
        n = b[p] - 0x11
        out += b[p + 1:p + 1 + n]
        p += 1 + n
        after_literals = True
    try:
        while p < total:
            v = b[p]
            p += 1
            if v < 0x10:
                if after_literals:
                    return None
                if v == 0:
                    v = b[p] + 0xf
                    p += 1
                out += b[p:p + v + 3]
                p += v + 3
                after_literals = True
                continue
            if v >= 0x40:
                dist, n = 1 + ((v >> 2) & 7) + b[p] * 8, (v >> 5) - 1
                p += 1
            else:
                n = v & (0x1f if v >= 0x20 else 7)
                if n == 0:
                    n = b[p] + (0x1f if v >= 0x20 else 7)
                    p += 1
                dist = (b[p] >> 2) + b[p + 1] * 64
                p += 2
                if v >= 0x20:
                    dist += 1
                elif dist + ((v & 8) << 11):
                    dist += ((v & 8) << 11) + 0x4000
                elif n != 1:  # the end of a half
                    p = 0x10 + ((p - 0x11) // WAD_HALF + 1) * WAD_HALF
                    after_literals = False
                    continue
            if dist:
                frm, n = len(out) - dist, n + 2
                if frm < 0:
                    return None
                out += out[frm:frm + n] if dist >= n else (bytes(out[frm:]) * (n // dist + 1))[:n]
            k = b[p - 2] & 3
            out += b[p:p + k]
            p += k
            after_literals = k != 0
    except IndexError:
        return None
    return bytes(out)


def places(b, what, step=1):
    at = b.find(what)
    while at >= 0:
        if at % step == 0:
            yield at
        at = b.find(what, at + 1)


# ---- the EE's code ----

def ee_regions(b):
    """[(first, end)] of the bytes with EE code: four `jr ra` or more, each near the next."""
    out, first, last, n = [], None, 0, 0
    for at in places(b, JR_RA, 4):
        if first is not None and at - last > NEAR:
            if n >= 4:
                out.append((first, last))
            first, n = None, 0
        if first is None:
            first = at
        last, n = at, n + 1
    if first is not None and n >= 4:
        out.append((first, last))
    return [(max(0, lo - NEAR), min(len(b) & ~3, hi + 8)) for lo, hi in out]


def decodes(words, k):
    near = words[max(0, k - 24):k + 25]
    return sum(r5900dis.text(w)[0] == ".word" for w in near) <= 1 and sum(w == 0 for w in near) <= len(near) // 2


def lane_again(w):
    """MAXbc / MINIbc into the broadcast register, a lane after the broadcast's own written"""
    fn, ft, fd, dest = w & 63, (w >> 16) & 31, (w >> 6) & 31, (w >> 21) & 15
    lane = 8 >> (fn & 3)
    return 0x10 <= fn <= 0x17 and ft == fd != 0 and dest & lane and dest & (lane - 1)


def matters(words, k, targets):
    """mips2cpp.py's constants with the old rule and the new over the function around the branch-likely at k: is an instruction otherwise?"""
    return next(otherwise(words, k, targets), None) is not None


def start_of(words, k):
    lo = k
    while lo > 0 and k - lo < 4096 and words[lo - 2] != 0x03e00008:
        lo -= 1
    return lo


def otherwise(words, k, targets):
    """The instructions after the branch-likely at k that the two rules translate each its own way: (their place, the old C++, the new)"""
    lo = start_of(words, k)
    old, new = mips2cpp.Ctx(None), mips2cpp.Ctx(None)
    kept = None
    for i in range(lo, min(len(words), k + 4096)):
        w = words[i]
        mn, ops = r5900dis.text(w, 4 * i)
        if i in targets:
            old.reset()
            new.reset()
        a, br = mips2cpp.tr(4 * i, w, mn, ops, old)
        b, _ = mips2cpp.tr(4 * i, w, mn, ops, new)
        if i > k + 1 and a != b:
            yield i, a, b
        if kept is not None:
            old.consts = kept[0]
            new.consts = {r: v for r, v in kept[1].items() if i not in targets or new.consts.get(r) == v}
            kept = None
        if br is not None and br[0] == "likely":
            kept = dict(old.consts), dict(new.consts)
        if i > k + 1 and (words[i - 1] == 0x03e00008 or old.consts == new.consts and kept is None):
            return


def key(words, k, before=6, after=6):
    """The code around, but for what the linker writes: the same in another level"""
    return tuple(w >> 26 if w >> 26 in (2, 3) else w if w >> 26 in (0, 1, 0x11, 0x12, 0x1c) else w >> 16 for w in words[max(0, k - before):k + after + 1])


def branches(words):
    """(the branch-likelies' places, where every branch goes). Not one that crosses a function's start, `addiu sp,sp,-N` soon after a
    `jr ra`: it is a table's word that reads as a branch."""
    likely, targets = [], set()
    starts = [k for k, w in enumerate(words) if w >> 15 == 0x27bd8000 >> 15 and 0x03e00008 in words[max(0, k - 12):k]]
    for k, w in enumerate(words):
        op = w >> 26
        if op in (0x11, 0x12):
            if (w >> 21) & 31 != 8:  # (BC1x, BC2x)
                continue
        elif not regflow.is_branch(w):
            continue
        to = k + 1 + (w & 0xffff) - ((w & 0x8000) << 1)
        if bisect.bisect_right(starts, k) != bisect.bisect_right(starts, to):
            continue
        targets.add(to)
        if op in (0x14, 0x15, 0x16, 0x17) or op == 1 and (w >> 16) & 2 or op in (0x11, 0x12) and (w >> 17) & 1:
            likely.append(k)
    return likely, targets


def scan_ee(b):
    """[(shape, offset, instruction, key)]"""
    out = []
    for lo, hi in ee_regions(b):
        words = struct.unpack_from("<%dI" % ((hi - lo) // 4), b, lo)
        for k, w in enumerate(words):
            if w >> 25 == 0x25 and lane_again(w) and decodes(words, k):
                out.append(("minmax ee", lo + 4 * k, "%s %s" % r5900dis.text(w), key(words, k)))
        likely, targets = branches(words)
        for k in likely:
            if k + 1 in targets and k + 1 < len(words) and decodes(words, k):
                shape = "likely, matters" if matters(words, k, targets) else "likely"
                text = "%s %s" % r5900dis.text(words[k], 4 * k + lo)
                out.append((shape, lo + 4 * k, text + "; " + "%s %s" % r5900dis.text(words[k + 1]), key(words, k)))
    return out


# ---- the VUs' ----

LOWER = {0, 1, 4, 5, 8, 9, *range(0x10, 0x19), 0x1a, 0x1b, 0x1c, 0x20, 0x21, 0x24, 0x25, 0x28, 0x29, *range(0x2c, 0x30)}
LOWER1 = {0x30, 0x31, 0x32, 0x34, 0x35}
LOWER2 = {*range(0x30, 0x32), *range(0x34, 0x44), 0x64, 0x68, 0x69, 0x6c, *range(0x70, 0x77), *range(0x78, 0x7f)} - {0x77}
UPPER2 = {*range(0, 0x20), *range(0x20, 0x2b), 0x2c, 0x2d, 0x2e, 0x2f}


def op2(w):
    return ((w >> 4) & 0x7c) | w & 3


def vu_pair(lo, up):
    if up & 0x06000000 or (lo | up) == 0:
        return False
    if up & 63 >= 0x3c:
        if op2(up) not in UPPER2:
            return False
    elif up & 63 >= 0x30:
        return False
    if up >> 31:  # (LOI: the lower word is a number)
        return True
    if lo >> 25 != 0x40:
        return lo >> 25 in LOWER
    return op2(lo) in LOWER2 if lo & 63 >= 0x3c else lo & 63 in LOWER1


def vu_text(up):
    mn, ops = r5900dis._vu(up & 0x01ffffff) or ("?", "")
    return "%s %s" % (mn[1:], ops)


def reads_div(low):
    """FSEQ, FSOR, or FSAND with one of the bits a division sets (I and D, and their sticky ones)"""
    return low >> 25 in (0x14, 0x17) or low >> 25 == 0x16 and (low >> 10 & 0x800 | low & 0x7ff) & 0xc30 != 0


def scan_vu(b):
    out = []
    for skew, what in ((0, VU_NOPS[0]), (4, VU_NOPS[1])):  # (where the NOP's word is in its pair)
        done = {}
        for at in places(b, what, 4):
            at -= skew
            if at < 0 or at + 8 > len(b) or done.get(at % 8, 0) > at:
                continue
            pair = lambda p: vu_pair(*struct.unpack_from("<II", b, p))  # noqa: E731
            if not pair(at):
                continue
            lo = hi = at
            while lo >= 8 and at - lo < 2048 * 8 and pair(lo - 8):
                lo -= 8
            while hi + 16 <= len(b) and hi - at < 2048 * 8 and pair(hi + 8):
                hi += 8
            done[at % 8] = hi + 8
            n = (hi - lo) // 8 + 1
            if n < 8:
                continue
            w = struct.unpack_from("<%dI" % (2 * n), b, lo)
            for k in range(n):
                low, up = w[2 * k], w[2 * k + 1]
                if lane_again(up):
                    out.append(("minmax vu", lo + 8 * k, vu_text(up), w[max(0, 2 * k - 8):2 * k + 10]))
                if not up >> 31 and low >> 25 == 0x40 and low & 63 >= 0x3c and op2(low) in (0x38, 0x39, 0x3a):
                    for d in range(1, 5):
                        if k + d < n and not w[2 * (k + d) + 1] >> 31 and reads_div(w[2 * (k + d)]):
                            text = {0x38: "div", 0x39: "sqrt", 0x3a: "rsqrt"}[op2(low)]
                            f = w[2 * (k + d)]
                            text += ", %s 0x%x %d after" % ({0x14: "fseq", 0x16: "fsand", 0x17: "fsor"}[f >> 25], (f >> 10) & 0x800 | f & 0x7ff, d)
                            out.append(("divflag vu", lo + 8 * k, text, w[max(0, 2 * k - 8):2 * k + 10]))
                            break
    return list({(x[0], x[1]): x for x in out}.values())  # (a run is met by both of its NOPs)


# ---- --code ----

def show_ee(b, at, name):
    lo, hi = max(at % 4, at - 4 * 4096), min(len(b), at + 4 * 4096)
    words = struct.unpack_from("<%dI" % ((hi - lo) // 4), b, lo)
    k = (at - lo) // 4
    first, last = start_of(words, k), k
    _, targets = branches(words)
    while last + 2 < len(words) and words[last - 1] != 0x03e00008:
        last += 1
    other = {i: (x, y) for i, x, y in otherwise(words, k, targets)}
    for i in range(first, last + 1):
        mn, ops = r5900dis.text(words[i], name + 4 * (i - k))
        print("%s %s%08x  %08x  %-10s %s" % (">" if i == k else " ", ":" if i in targets else " ", name + 4 * (i - k), words[i], mn, ops))
        if i in other:
            print("        the old rule: %s\n        the new one:  %s" % other[i])


def show_vu(b, at, name):
    for p in range(max(at % 8, at - 8 * 24), min(len(b) - 7, at + 8 * 25), 8):
        low, up = struct.unpack_from("<II", b, p)
        if up >> 31:
            text = "loi %g" % struct.unpack("<f", struct.pack("<I", low))
        elif low >> 25 == 0x40:
            text = "%s %s" % (r5900dis._vu(low & 0x01ffffff) or ("?", ""))
        else:
            text = "op 0x%02x dest %x t%d s%d 0x%03x" % (low >> 25, (low >> 21) & 15, (low >> 16) & 31, (low >> 11) & 31, low & 0x7ff)
        print("%s %08x  %08x %08x  %-34s %s" % (">" if p == at else " ", name + p - at, up, low, vu_text(up), text))


def show(path, base, places_):
    opened(path)
    segs = [(0, len(g_file), base)] if base is not None else segments(g_file)
    for text in places_:
        name = [int(x, 0) for x in text.split("+")]
        b, at = (unwad(g_file, name[0]), name[1]) if len(name) == 2 else (g_file, name[0])
        at = next((at - a + o for o, n, a in segs if a <= at < a + n), at) if len(name) == 1 else at
        print("== %s %s" % (os.path.basename(path), text))
        if b is None or not 0 <= at <= len(b) - 8:
            sys.exit("%s: not in the file" % text)
        (show_vu if vu_pair(*struct.unpack_from("<II", b, at)) else show_ee)(b, at, name[-1])


# ---- the files ----

g_file = None


def opened(path):
    global g_file
    with open(path, "rb") as f:
        g_file = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)


def stream(at):
    """(its offset, the bytes unpacked, whether there is code, the finds)"""
    b = unwad(g_file, at)
    if b is None:
        return at, 0, False, []
    code = len(ee_regions(b)) > 0
    return at, len(b), code, (scan_ee(b) if code else []) + scan_vu(b)


def segments(b):
    """[(offset, size, address)] of an ELF"""
    if b[:4] != b"\x7fELF" or b[4] != 1:
        return []
    at, size, n = struct.unpack_from("<I", b, 0x1c)[0], *struct.unpack_from("<HH", b, 0x2a)
    ph = [struct.unpack_from("<8I", b, at + k * size) for k in range(n)]
    return [(p[1], p[4], p[2]) for p in ph if p[0] == 1]


def scan(path, base, jobs):
    opened(path)
    b = g_file
    segs = [(0, len(b), base)] if base is not None else segments(b)

    def place(at):
        return next(("0x%08x" % (at - o + a) for o, n, a in segs if o <= at < o + n), "0x%x in the file" % at)
    finds = [(s, place(at), text, k) for s, at, text, k in scan_ee(b) + scan_vu(b)]
    code = len(ee_regions(b))
    wads = list(places(b, b"WAD"))
    n = size = 0
    with multiprocessing.Pool(jobs, opened, (path,)) as pool:
        for at, bytes_, has, found in pool.imap_unordered(stream, wads, 16):
            n, size, code = n + (bytes_ > 0), size + bytes_, code + has
            finds += [(s, "0x%x+0x%x" % (at, o), text, k) for s, o, text, k in found]
    return finds, "%d places with EE code, %d WAD streams, %d MB unpacked" % (code, n, size >> 20)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("files", nargs="+")
    ap.add_argument("--base", type=lambda x: int(x, 0), help="where the game loads the files")
    ap.add_argument("--all", action="store_true", help="every place, not one for each piece of code")
    ap.add_argument("--jobs", type=int, default=os.cpu_count())
    ap.add_argument("--code", nargs="+", metavar="ADDRESS", help="print the function, or the VU instructions, around these places of the file")
    o = ap.parse_args()
    if o.code:
        for path in o.files:
            show(path, o.base, o.code)
        return
    for path in o.files:
        finds, read = scan(path, o.base, o.jobs)
        print("== %s: %s" % (os.path.basename(path), read))
        for shape in SHAPES:
            same = {}
            for _, at, text, k in sorted(x for x in finds if x[0] == shape):
                same.setdefault(k, []).append((at, text))
            print("%-16s %d (%d in all)" % (shape, len(same), sum(map(len, same.values()))))
            for v in same.values():
                for at, text in v if o.all else v[:1]:
                    print("    %s  %s%s" % (at, text, "  (%d times)" % len(v) if len(v) > 1 and not o.all else ""))
        sys.stdout.flush()


if __name__ == "__main__":
    main()
