#!/usr/bin/env python3
"""Compare original MRPT tables and GS traces with replacement filenames. No image I/O."""
import argparse
from collections import Counter, defaultdict
import csv
import ctypes
import ctypes.util
from functools import lru_cache
from pathlib import Path
import re
import struct
import sys
import zipfile

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "cook"))
import textures
from rac3_gameplay import wad_decompress

library = ctypes.util.find_library("xxhash")
if not library:
    sys.exit("Install the xxHash shared library with XXH3 support.")
xxh = ctypes.CDLL(library).XXH3_64bits
xxh.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
xxh.restype = ctypes.c_uint64


def digest(data):
    return f"{xxh(data, len(data)):x}"


@lru_cache(maxsize=1)
def block_order():
    # Inverse of the engine's GS addr8, within a single block.
    y, x = np.indices((16, 16))
    column = (y >> 2) * 64
    lane = ((x & 1) << 2) | ((x & 2) << 3) | (((x ^ y ^ (y << 1)) & 4) << 3)
    byte = (x >> 3) * 2 + ((y >> 1) & 1)
    return np.argsort((column + lane + (y & 1) * 8 + byte).ravel())


def t8(data, w, h):
    if min(w, h) < 16:
        return data
    rows = np.frombuffer(data, np.uint8).reshape(h // 16, 16, w // 16, 16)
    blocks = rows.transpose(0, 2, 1, 3).reshape(-1, 256)
    return blocks[:, block_order()].tobytes()


def candidates(texture):
    """All contiguous LOD ranges, named by first and last mip (inclusive)."""
    w, h = texture["width"], texture["height"]
    if not (0 < w <= 1024 and 0 < h <= 1024) or (w & (w - 1)) or (h & (h - 1)):
        return
    palette = digest(textures.reordered(texture["palette"]))
    levels = []
    for m, raw in enumerate(texture["mips"]):
        mw, mh = w >> m, h >> m
        if not mw or not mh or len(raw) != mw * mh:
            break
        levels.append(t8(raw, mw, mh))
    for start in range(len(levels)):
        tw, th = w.bit_length() - 1 - start, h.bit_length() - 1 - start
        bits = 19 | (tw << 6) | (th << 10)
        for end in range(start, len(levels)):
            pixels = digest(b"".join(levels[start:end + 1]))
            yield start, end, f"{pixels}-{palette}-{bits:08x}"


def glyph_matches(raw, palette, pack):
    """Diagnose the two common region extents on a 256x128 T8 font sheet.
    A name supplies no origin. Report only proven in-bounds windows, once per key.
    """
    for w in (17, 25):
        suffix = f"-{palette}-r{w}x17-00001e13"
        wanted = {k for k in pack if k.endswith(suffix)}
        if not wanted:
            continue
        sheet = np.frombuffer(raw, np.uint8).reshape(128, 256)
        windows = np.lib.stride_tricks.sliding_window_view(sheet, (17, w))
        for (y, x) in np.ndindex(windows.shape[:2]):
            key = digest(windows[y, x].tobytes()) + suffix
            if key in wanted:
                yield x, y, key
                wanted.remove(key)
                if not wanted:
                    break


def normalize(stem):
    match = re.fullmatch(r"([a-f0-9]{1,16})(?:-([a-f0-9]{1,16}))?"
                         r"(?:-r([0-9]{1,10}x[0-9]{1,10}|[a-f0-9]{1,16}))?-([a-f0-9]{1,8})", stem.lower())
    if not match:
        return None
    tex, pal, region, flags = match.groups()
    key = f"{int(tex, 16):x}"
    if pal:
        key += f"-{int(pal, 16):x}"
    if region:
        if "x" in region:
            w, h = map(int, region.split("x"))
        else:
            x0, x1, y0, y1 = struct.unpack("<4h", int(region, 16).to_bytes(8, "little"))
            w, h = x1 - x0, y1 - y0
        if w < 0 or h < 0:
            return None
        if w or h:
            key += f"-r{w}x{h}"
    return f"{key}-{int(flags, 16) & ~0x4000:08x}"


def files(root):
    if root.is_dir():
        yield from (path for path in root.rglob("*") if path.is_file())
    else:
        with zipfile.ZipFile(root) as archive:
            for info in archive.infolist():
                if not info.is_dir():
                    yield Path(info.filename.replace("\\", "/"))


def tables(root):
    for path in sorted(root.rglob("*.mrpt")):
        rel = path.relative_to(root)
        kind = "armor" if "armor" in rel.parts else path.stem.removeprefix("textures_")
        if kind == "textures":
            kind = "moby"
        for t in textures.read_mrpt(path.read_bytes()):
            # RAC1 armor tables wrap a PIF2 inside a zero-size MRPT entry.
            if kind == "armor" and not t["width"] and t["mips"]:
                data = t["mips"][0]
                if len(data) >= 0x430 and data[16:20] == b"2FIP":
                    w, h = struct.unpack_from("<II", data, 24)
                    t.update(width=w, height=h, palette=data[48:0x430], mips=[])
                    at = 0x430
                    while w and h and at + w*h <= len(data):
                        t["mips"].append(data[at:at + w*h])
                        at += w*h
                        w, h = w // 2, h // 2
            yield str(rel), kind, t
    # RAC2's sky has an index-order CLUT like its MRPT layout.
    for path in sorted(root.rglob("sky.mrps")):
        data = path.read_bytes()
        if data[:8] != struct.pack("<4sI", b"MRPS", 1):
            raise ValueError(f"{path}: unknown sky version")
        n, = struct.unpack_from("<I", data, 16)
        at = 20
        for i in range(n):
            w, h = struct.unpack_from("<HH", data, at)
            pal, at = textures.take(data, at + 4, 1024)
            raw, at = textures.take(data, at, w*h)
            yield str(path.relative_to(root)), "sky", dict(index=i, width=w, height=h,
                                                         palette=textures.reordered(pal), mips=[raw])


def extras(root):
    """Additional RAC1 T8 banks from the extracted disc's levels/level*/data.wad."""
    for path in sorted(root.glob("level*/data.wad")):
        wad = path.read_bytes()

        def part(offset):
            at, size = struct.unpack_from("<II", wad, offset)
            return wad[at:at + size]

        ix, vram = part(16), part(24)
        data = bytes(wad_decompress(part(80)))

        def bank(kind, i, buf, pal, tx, w, h):
            if min(pal, tx) < 0 or pal + 1024 > len(buf) or tx + w * h > len(buf):
                raise ValueError(f"{path.parent.name} {kind} {i} out of bounds")
            return path.parent.name, kind, dict(index=i, width=w, height=h,
                                               palette=buf[pal:pal + 1024], mips=[buf[tx:tx + w*h]])

        for offset, kind in [(0x50, "particle"), (0x58, "effect")]:
            n, at = struct.unpack_from("<II", ix, offset)
            base, = struct.unpack_from("<I", ix, 0x64 if kind == "particle" else 0x68)
            for i in range(n):
                pal, tx, w, h = struct.unpack_from("<4I", ix, at + 16*i)
                if kind == "particle":
                    tx, w = w, h
                yield bank(kind, i, data, base + pal, base + tx, w, h)
        n, at = struct.unpack_from("<II", ix, 0x28)
        for i in range(n):
            w, h, _, pal, tx = struct.unpack_from("<5h", ix, at + 48*i + 32)
            if w > 0 and h > 0:
                yield bank("billboard", i, vram, pal*256, tx*256, w, h)
        sky, = struct.unpack_from("<I", ix, 16)
        if sky:
            n, at, base = struct.unpack_from("<h2xII", data, sky + 12)
            for i in range(n):
                pal, tx, w, h = struct.unpack_from("<4I", data, sky + at + 16*i)
                yield bank("sky", i, data, sky + base + pal, sky + base + tx, w, h)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pack", type=Path, help="replacements directory or serial.zip")
    parser.add_argument("output", type=Path, help="TSV of names, one per hypothesis")
    parser.add_argument("--mrp", type=Path, help="assets/generated/mrp")
    parser.add_argument("--levels", type=Path, help="RAC1 disc/levels")
    parser.add_argument("--glyphs", action="store_true", help="check 17x17 and 25x17 font windows")
    parser.add_argument("--trace", type=Path, action="append", default=[])
    args = parser.parse_args()
    if not (args.mrp or args.levels or args.trace):
        parser.error("provide at least one of --mrp, --levels or --trace")
    for root in (args.mrp, args.levels):
        if root is not None and not root.is_dir():
            parser.error(f"missing directory {root}")
    if args.output.exists():
        parser.error(f"choose a new output file, {args.output} already exists")
    pack = Counter(normalize(p.stem) for p in files(args.pack) if p.suffix.lower() in (".dds", ".png"))
    invalid = pack.pop(None, 0)
    print("files", sum(pack.values()), "keys", len(pack), "invalid", invalid,
          "regions", sum("-r" in k for k in pack), "PSMs", Counter(int(k[-8:], 16) & 63 for k in pack))
    pixels = {k.partition("-")[0] for k in pack}
    cluts = {k.split("-")[1] for k in pack if k.count("-") >= 2 and not k.split("-")[1].startswith("r")}
    counts, matched = defaultdict(Counter), set()
    by_lod, by_kind = defaultdict(set), defaultdict(set)
    sheets, regions = set(), set()
    with args.output.open("x", encoding="utf-8", newline="") as out:
        writer = csv.writer(out, delimiter="\t", lineterminator="\n")
        writer.writerow("source kind index width height first last name match".split())
        for root, reader in [(args.mrp, tables), (args.levels, extras)]:
            if root is None:
                continue
            for source, kind, t in reader(root):
                names = list(candidates(t))
                result = "unavailable"
                prefix = (source, kind, t["index"], t["width"], t["height"])
                if not names:
                    writer.writerow((*prefix, "-", "-", "-", 0))
                else:
                    result = "neither"
                    if names[0][2].split("-")[1] in cluts:
                        result = "clut"
                    if any(k.split("-")[0] in pixels for _, _, k in names):
                        result = "pixels"
                    for first, last, key in names:
                        writer.writerow((*prefix, first, last, key, int(key in pack)))
                        if key in pack:
                            matched.add(key)
                            category = "lower" if first else "chain" if last else "base"
                            by_lod[category].add(key)
                            by_kind[kind].add(key)
                            if result not in ("base", "chain", "lower"):
                                result = category
                counts[kind][result] += 1
                if args.glyphs and kind == "effect" and names and (t["width"], t["height"]) == (256, 128):
                    base = names[0][2]
                    if base not in sheets:
                        sheets.add(base)
                        for x, y, key in glyph_matches(t["mips"][0], base.split("-")[1], pack):
                            regions.add(key)
                            writer.writerow((source, "glyph", f"{t['index']}@{x},{y}", 256, 128, 0, 0, key, 1))
        print("static keys matched", len(matched))
        earlier = set()
        for category in ("base", "chain", "lower"):
            print(category, "additional keys", len(by_lod[category] - earlier))
            earlier.update(by_lod[category])
        print("static misses", Counter("region" if "-r" in k else int(k[-8:], 16) & 63
                                       for k in pack.keys() - matched))
        if args.glyphs:
            print("distinct sheets", len(sheets), "in-bounds region keys", len(regions))
            matched.update(regions)
        for path in args.trace:
            trace = set()
            unsupported = 0
            for row in path.read_text().splitlines():
                key, tex0, _texa = row.split("\t")
                t = int(tex0, 16)
                writer.writerow((path.name, "GS", tex0, 1 << (t >> 26 & 15), 1 << (t >> 30 & 15),
                                 0, 0, key, int(key in pack)))
                if key == "unsupported":
                    unsupported += 1
                else:
                    trace.add(key)
            print(path.name, "unique", len(trace), "hits", len(trace & pack.keys()),
                  "new", len((trace & pack.keys()) - matched), "unsupported", unsupported,
                  "region hits", sum("-r" in k for k in trace & pack.keys()))
            matched.update(trace & pack.keys())
    print("kind total base chain lower pixels clut neither unavailable distinct_hits")
    for kind, c in sorted(counts.items()):
        print(kind, sum(c.values()), *(c[k] for k in "base chain lower pixels clut neither unavailable".split()),
              len(by_kind[kind]))
    print("all distinct matched", len(matched))


if __name__ == "__main__":
    main()
