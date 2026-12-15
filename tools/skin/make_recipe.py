#!/usr/bin/env python3
"""tools/skin/make_recipe.py - a painter's skin texture into a recipe we can share (docs/skins.md, "Skins we ship").

A skin painted over the game's texture (a recolour of it, as most are) still holds the game's picture, so it is not
shipped as a PNG. This writes instead the difference from the original, texel by texel (painted - original + 128, per
channel, mod 256): noise without the original, the painted texture again with it. rac::skin::apply() does the reverse at
load, on the texture the player dumped from their own disc.

    make_recipe.py --texture <16-hex hash> --original <dumped original.png> --painted <painted.png> --out <mod>/skins/<id>
                   [--name "Player 3"] [--author <who>] [--character hero] [--game rac1] [--slot 3]

The original is the game's texture as the texture dump writes it (mods/_dump/textures/<hash>.png): the hash is its name.
A painted texture a whole multiple of the original's size (2x: 512 x 512 over 256 x 256) is taken over the original with
each texel repeated (the recipe's "scale").
Writes <out>/<hash>.diff.png and adds the texture to <out>/skin.json (made if missing, other textures kept), then reads
both back and checks that the recipe gives the painted texture exactly. Never commit the original or the painted PNG.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cook"))
import png  # noqa: E402  (tools/cook/png.py)


def load_rgba(path):
    with open(path, "rb") as f:
        info = png.read(f.read())
    return info["width"], info["height"], b"".join(png.rgba_rows(info))


def upscale(w, h, rgba, k):
    """each texel repeated k x k (rac::skin::upscale)"""
    if k == 1:
        return rgba
    rows = []
    for y in range(h):
        row = b"".join(rgba[(y * w + x) * 4:(y * w + x) * 4 + 4] * k for x in range(w))
        rows.extend([row] * k)
    return b"".join(rows)


def make_diff(orig, painted):
    return bytes((p - o + 128) & 0xff for o, p in zip(orig, painted))


def apply_diff(orig, diff):
    return bytes((o + d + 128) & 0xff for o, d in zip(orig, diff))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--texture", required=True, help="the original texture's hash, 16 hex digits")
    ap.add_argument("--original", required=True)
    ap.add_argument("--painted", required=True)
    ap.add_argument("--out", required=True, help="the skin's folder: <mod>/skins/<id>")
    ap.add_argument("--name")
    ap.add_argument("--author")
    ap.add_argument("--character", default="hero")
    ap.add_argument("--game", help="rac1, rac2, rac3, dl (default: any)")
    ap.add_argument("--slot", type=int, help="the player (1..4) it goes to when nobody chose")
    a = ap.parse_args(argv)

    h = a.texture.lower()
    if len(h) != 16 or any(c not in "0123456789abcdef" for c in h):
        ap.error("--texture: 16 hex digits")
    ow, oh, orig = load_rgba(a.original)
    pw, ph, painted = load_rgba(a.painted)
    k = pw // ow if ow and pw % ow == 0 else 0
    if k < 1 or k > 8 or (ow * k, oh * k) != (pw, ph):
        print(f"make_recipe: the painted texture is {pw}x{ph}, the original {ow}x{oh}: paint it at the original's size or "
              "a whole multiple of it (up to 8)", file=sys.stderr)
        return 1
    orig, ow, oh = upscale(ow, oh, orig, k), pw, ph
    if orig == painted:
        print("make_recipe: the painted texture is the original: nothing to do", file=sys.stderr)
        return 1

    os.makedirs(a.out, exist_ok=True)
    diff_name = f"{h}.diff.png"
    diff = make_diff(orig, painted)
    rows = [diff[y * ow * 4:(y + 1) * ow * 4] for y in range(oh)]
    with open(os.path.join(a.out, diff_name), "wb") as f:
        f.write(png.write(ow, oh, rows, 6))

    sj = os.path.join(a.out, "skin.json")
    skin = {}
    if os.path.exists(sj):
        with open(sj, encoding="utf-8") as f:
            skin = json.load(f)
    for key, val in (("name", a.name), ("author", a.author), ("character", a.character), ("game", a.game),
                     ("slot_default", a.slot)):
        if val is not None:
            skin[key] = val
    entry = {"diff": diff_name}
    if k > 1:
        entry["scale"] = k
    skin.setdefault("textures", {})[h] = entry
    with open(sj, "w", encoding="utf-8") as f:
        json.dump(skin, f, indent=2)
        f.write("\n")

    # read back: the recipe on the original gives the painted texture
    dw, dh, back = load_rgba(os.path.join(a.out, diff_name))
    if (dw, dh) != (ow, oh) or apply_diff(orig, back) != painted:
        print("make_recipe: the written diff does not give the painted texture back", file=sys.stderr)
        return 1
    print(f"make_recipe: {sj}: texture {h} as {diff_name} ({ow}x{oh}{f', the original x{k}' if k > 1 else ''}), checked")
    return 0


if __name__ == "__main__":
    sys.exit(main())
