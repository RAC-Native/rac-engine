#!/usr/bin/env python3
"""Rasterize SVG drawings into the strip a game or the engine embeds (rac/glyphs/glyphs.h). Requires CairoSVG.

  pack_svg.py <out.abgr>[,<out2.abgr>...] <name>:<w>x<h> ... --from <dir> [--scale 8] [--check]

Each <dir>/<name>.svg is drawn <w> x <h> game pixels large at `scale` pixels each; the images follow one another without
padding, four bytes a pixel (A, B, G, R: a big-endian 0xAABBGGRR word), straight colour, the GS's alpha (0..128). With
several outputs the drawings are split at the names given as "/": pack_svg.py a.abgr,b.abgr x:16x16 / y:16x16.
--check compares with the files instead of writing them. Builds need no CairoSVG: the strips are committed.
"""
import argparse
import sys
from io import BytesIO
from pathlib import Path

import cairocffi as cairo
import cairosvg


def raster(path, w, h):
    png = cairosvg.svg2png(url=str(path), output_width=w, output_height=h)
    surface = cairo.ImageSurface.create_from_png(BytesIO(png))
    if surface.get_format() != cairo.FORMAT_ARGB32:
        sys.exit(f"{path}: no alpha channel")
    data = bytearray()
    for pixel in memoryview(surface.get_data()).cast("I"):  # Cairo's colour is premultiplied
        a = pixel >> 24
        rgb = [min(255, (((pixel >> s) & 255) * 255 + a // 2) // max(a, 1)) for s in (0, 8, 16)]
        data.extend(((a + 1) // 2, *rgb))
    return data


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out")
    p.add_argument("drawings", nargs="+")
    p.add_argument("--from", dest="src", type=Path, required=True)
    p.add_argument("--scale", type=int, default=8)
    p.add_argument("--check", action="store_true")
    a = p.parse_args()
    groups = [[]]
    for d in a.drawings:
        if d == "/":
            groups.append([])
            continue
        name, size = d.split(":")
        w, h = map(int, size.split("x"))
        groups[-1].append((name, w, h))
    outs = [Path(o) for o in a.out.split(",")]
    if len(outs) != len(groups):
        sys.exit("as many outputs as groups")
    for out, group in zip(outs, groups):
        strip = b"".join(raster(a.src / f"{n}.svg", w * a.scale, h * a.scale) for n, w, h in group)
        if not a.check:
            out.write_bytes(strip)
        elif out.read_bytes() != strip:
            sys.exit(f"{out} is out of date: run without --check")


if __name__ == "__main__":
    main()
