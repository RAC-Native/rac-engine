#!/usr/bin/env python3
"""tests/verify/read_trace.py <file>: tools/behav_trace/verify_trace.py on the trace that trace_test wrote (<file>.r1bt, its values in
<file>.txt): every value read back, every value changed found, by the comparison and by the digest."""
import contextlib
import io
import pathlib
import random
import struct
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools" / "behav_trace"))
import verify_trace as v  # noqa: E402

MADE = sys.argv.pop(1)
TRACE = pathlib.Path(MADE + ".r1bt").read_bytes()


def flat(record):
    """A record's values in their order, the floats' bits"""
    out = []
    for name, x in vars(record).items():
        if name in ("mobys", "audio"):
            continue
        for y in x if isinstance(x, tuple) else (x,):
            out.append(v.float_bits(y) if isinstance(y, float) else y)
    return out


class Trace(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.dir = pathlib.Path(d.name)

    def file(self, name, data):
        p = self.dir / name
        p.parent.mkdir(exist_ok=True)
        p.write_bytes(data)
        return str(p)

    def run_tool(self, *args):
        """(exit code, what it said)"""
        said, argv = io.StringIO(), sys.argv
        sys.argv = ["verify_trace.py", *map(str, args)]
        try:
            with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
                return v.main(), said.getvalue()
        finally:
            sys.argv = argv

    def test_values(self):
        got = []
        with open(MADE + ".r1bt", "rb") as f:
            for frame in v.iter_frames(f, MADE):
                got += [("f", flat(frame))] + [("m", flat(m)) for m in frame.mobys] + [("a", flat(a)) for a in frame.audio]
        want = [(x[0], [int(n) for n in x[1:].split()]) for x in pathlib.Path(MADE + ".txt").read_text().splitlines()]
        # (a signalling NaN may come back quiet)
        quiet = lambda k, xs: (k, [x | 0x400000 if x & 0x7f800000 == 0x7f800000 and x & 0x7fffff else x for x in xs])  # noqa: E731
        self.assertEqual([quiet(*x) for x in got], [quiet(*x) for x in want])
        self.assertEqual(v.read_game(MADE + ".r1bt"), 3)

    def test_same(self):
        same = self.file("b/same.r1bt", TRACE)
        self.assertEqual(self.run_tool(MADE + ".r1bt", same), (0, "same.r1bt: OK (200 frames, byte-identical)\n"))
        self.assertEqual(self.run_tool(MADE + ".r1bt", same, "--float-eps", "0.1")[0], 0)
        digest = self.dir / "same.r1bd"
        self.assertEqual(self.run_tool("--digest", same, "-o", digest)[0], 0)
        self.assertEqual(self.run_tool(digest, same)[0], 0)
        self.assertEqual(self.run_tool(digest, digest)[0], 0)
        self.assertEqual(self.run_tool("--summary", same)[0], 0)
        self.file("a/same.r1bd", digest.read_bytes())
        self.assertEqual(self.run_tool("--dir", self.dir / "a", self.dir / "b")[0], 0)
        self.file("a/gone.r1bt", TRACE)
        self.assertEqual(self.run_tool("--dir", self.dir / "a", self.dir / "b")[0], 1)

    def test_one_byte(self):
        digest = self.dir / "d.r1bd"
        self.run_tool("--digest", MADE + ".r1bt", "-o", digest)
        # (the bytes nothing is in: a frame's last word, a moby's u16 after `drawn`; the counts change the file's shape)
        ends, holds, at = [], [], 16
        while at < len(TRACE):
            mobys, sounds = struct.unpack_from("<II", TRACE, at + 132)
            holds += range(at, at + 132)
            for k in range(mobys):
                m = at + 144 + 48 * k
                holds += [*range(m, m + 14), *range(m + 16, m + 48)]
            holds += range(at + 144 + 48 * mobys, at + 144 + 48 * mobys + 16 * sounds)
            at += 144 + 48 * mobys + 16 * sounds
            ends.append(at)
        rnd = random.Random(3)
        for at in [*holds[:132], *(rnd.choice(holds) for _ in range(150))]:
            data = bytearray(TRACE)
            data[at] ^= 1 << rnd.randrange(8)
            changed = self.file("changed.r1bt", data)
            self.assertEqual(self.run_tool(MADE + ".r1bt", changed)[0], 1, "byte %d" % at)
            self.assertEqual(self.run_tool(digest, changed)[0], 1, "byte %d, by the digest" % at)
        short = self.file("short.r1bt", TRACE[:ends[-2]])  # (a run that ended a frame before)
        for a, b in ((MADE + ".r1bt", short), (short, MADE + ".r1bt"), (digest, short)):
            code, said = self.run_tool(a, b)
            self.assertEqual(code, 1)
            self.assertIn("frame count mismatch after 199 frames", said)
        for cut in (3, 17, ends[-1] - 1):
            with self.assertRaises(ValueError):
                self.run_tool(self.file("cut.r1bt", TRACE[:cut]), self.file("cut2.r1bt", TRACE[:cut]))

    def test_eps(self):
        frame = lambda x: TRACE[:16] + struct.pack(v.FRAME_HDR_FMT, *[0] * 11, x, *[0.0] * 9, *[0] * 5, *[0.0] * 7, *[0] * 5)  # noqa: E731
        one, near, nan, inf = (self.file("%d.r1bt" % k, frame(x)) for k, x in enumerate((1.0, 1.0625, float("nan"), float("inf"))))
        self.assertEqual(self.run_tool(one, near)[0], 1)
        self.assertEqual(self.run_tool(one, near, "--float-eps", "0.1")[0], 0)
        self.assertEqual(self.run_tool(one, near, "--float-eps", "0.01")[0], 1)
        for other in (nan, inf):
            self.assertEqual(self.run_tool(one, other, "--float-eps", "0.1")[0], 1)
            self.assertEqual(self.run_tool(other, other, "--float-eps", "0.1")[0], 0)


if __name__ == "__main__":
    unittest.main()
