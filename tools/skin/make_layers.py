#!/usr/bin/env python3
"""Add original detail artwork to a skin folder without reading or copying game pixels."""
import argparse
import json
import math
import re
from pathlib import Path

from make_recipe import load_rgba


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="folder already containing the artwork")
    parser.add_argument("--texture", required=True, help="16 hex digits")
    parser.add_argument("--size", required=True, help="original width x height, e.g. 64x32")
    parser.add_argument("--scale", type=int, choices=range(1, 9), default=1)
    parser.add_argument("--filter", choices=("nearest", "bilinear"), default="bilinear")
    parser.add_argument("--mask")
    parser.add_argument("--layer", action="append", required=True, metavar="FILE[:BLEND[:OPACITY[:REGION]]]")
    args = parser.parse_args(argv)
    key = args.texture.lower()
    if not re.fullmatch("[0-9a-f]{16}", key) or not re.fullmatch("[1-9][0-9]*x[1-9][0-9]*", args.size):
        parser.error("expected a 16-digit hash and WIDTHxHEIGHT")
    size = tuple(int(n) * args.scale for n in args.size.split("x"))

    def check(name):
        if not name or any(c in name for c in ("/", "\\", ":", "..")):
            parser.error("use a file name in the output folder")
        if load_rgba(args.out / name)[:2] != size:
            parser.error(f"{name} must be {size[0]}x{size[1]}")
        return name

    path = args.out / "skin.json"
    skin = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}
    textures = skin.setdefault("textures", {})
    if any(h.lower() == key for h in textures):
        parser.error("texture already exists, edit its recipe directly")
    layers = []
    entry = {"scale": args.scale, "filter": args.filter, "overlay": layers}
    if args.mask:
        entry["mask"] = check(args.mask)
    for spec in args.layer:
        parts = spec.split(":")
        if len(parts) > 4:
            parser.error("expected FILE[:BLEND[:OPACITY[:REGION]]]")
        name, blend, opacity, region = parts + [""] * (4 - len(parts))
        blend = blend or "normal"
        if blend not in ("normal", "multiply", "screen", "overlay", "add"):
            parser.error("unknown blend")
        try:
            weight = float(opacity or "1")
        except ValueError:
            parser.error("invalid opacity")
        if not math.isfinite(weight) or not 0 <= weight <= 1:
            parser.error("opacity must be 0..1")
        layer = {"file": check(name), "blend": blend, "opacity": weight}
        if region:
            if not args.mask or not region.isdecimal() or int(region) > 255:
                parser.error("region requires --mask and an integer 0..255")
            layer["region"] = int(region)
        layers.append(layer)
    textures[key] = entry
    path.write_text(json.dumps(skin, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
