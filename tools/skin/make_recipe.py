#!/usr/bin/env python3
"""tools/skin/make_recipe.py - a painter's skin texture into a recipe (docs/skins.md, "Skins we ship").

With --mask, a recipe that can be shared: for each region of the mask (flat region numbers in the red channel, 0 left
alone) the linear colour change (a 3 x 4 matrix) nearest to what the painter did, fitted to the two pictures. The recipe
holds the regions' shapes and twelve numbers each, nothing of the game's picture. --paint names the regions the painter
painted anew, with none of the game's picture left in them: those go into the recipe as they are, as an overlay.

Without --mask, the exact difference from the original, texel by texel (painted - original + 128, per channel, mod 256):
FOR LOCAL USE ONLY, NEVER SHARED. The original's drawing is plain to see in the difference, and whoever has the painted
picture too gets the original back exactly by subtracting. rac::skin::apply() does the reverse at load.

    make_recipe.py --texture <16-hex hash> --original <dumped original.png> --painted <painted.png> --out <mod>/skins/<id>
                   [--mask <regions.png> [--paint 1,2]] [--name "Player 3"] [--author <who>] [--character hero] [--game rac1] [--slot 3]

The original is the game's texture as the texture dump writes it (mods/_dump/textures/<hash>.png): the hash is its name.
A painted texture a whole multiple of the original's size (2x: 512 x 512 over 256 x 256) is taken over the original with
each texel repeated (the recipe's "scale").
With a mask the original is made larger smoothly instead ("filter": "bilinear"), and the mask is the painted one's size.
Writes <out>/<hash>.diff.png (or .mask.png and, with --paint, .overlay.png) and adds the texture to <out>/skin.json (made if missing, other textures kept), then reads
them back and checks that a diff gives the painted texture exactly, or says how far each region is from it. Never commit the original or the painted PNG.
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


def smooth(w, h, rgba, k):
    """bilinear at the texels' centres, the edges clamped (rac::skin's "filter": "bilinear", alpha-weighted)"""
    if k == 1:
        return rgba
    d = 2 * k

    def axis(size):
        out = []
        for p in range(size * k):
            a = min(max(2 * p + 1 - k, 0), (size - 1) * d)
            out.append((a // d, min(a // d + 1, size - 1), a % d))
        return out
    xs, out = axis(w), bytearray(w * k * h * k * 4)
    at = 0
    for y0, y1, fy in axis(h):
        r0, r1 = rgba[y0 * w * 4:(y0 + 1) * w * 4], rgba[y1 * w * 4:(y1 + 1) * w * 4]
        for x0, x1, fx in xs:
            samples = ((r0, x0*4, (d-fx)*(d-fy)), (r0, x1*4, fx*(d-fy)),
                       (r1, x0*4, (d-fx)*fy), (r1, x1*4, fx*fy))
            weights = [(row, i, row[i+3]*weight) for row, i, weight in samples if weight]
            alpha = sum(a for _, _, a in weights)
            out[at+3] = (alpha + d*d//2) // (d*d)
            if alpha:
                for c in range(3):
                    out[at+c] = (sum(row[i+c]*a for row, i, a in weights) + alpha//2) // alpha
            at += 4
    return bytes(out)


def solve(a, b):
    """a x = b (4 x 4, one or more right-hand sides), Gauss with pivots"""
    n = 4
    m = [list(a[i]) + list(b[i]) for i in range(n)]
    for i in range(n):
        p = max(range(i, n), key=lambda r: abs(m[r][i]))
        m[i], m[p] = m[p], m[i]
        for r in range(n):
            if r != i:
                f = m[r][i] / m[i][i]
                m[r] = [x - f * y for x, y in zip(m[r], m[i])]
    return [[m[i][n + c] / m[i][i] for i in range(n)] for c in range(len(b[0]))]


def matrix_apply(m, px):
    return [min(255, max(0, int(255 * (m[c * 4] * px[0] / 255 + m[c * 4 + 1] * px[1] / 255 + m[c * 4 + 2] * px[2] / 255 + m[c * 4 + 3]) + 0.5)))
            for c in range(3)]


def fit(pairs):
    """the matrix (12 numbers, colours 0..1) nearest to painted = M original over (original, painted) texels: least squares,
    a little pulled toward no change where the texels do not say (a region of one colour), then once more without the
    tenth that fits worst (the edges between regions)"""
    m = None
    for _ in range(2):
        use = pairs
        if m is not None and len(pairs) >= 40:
            far = sorted((sum(abs(a - b) for a, b in zip(matrix_apply(m, o), p)), i) for i, (o, p) in enumerate(pairs))
            use = [pairs[i] for _, i in far[:len(far) * 9 // 10]]
        pull = 1e-4 * len(use)
        a = [[pull if i == j else 0.0 for j in range(4)] for i in range(4)]
        b = [[pull if i == c else 0.0 for c in range(3)] for i in range(4)]
        for o, p in use:
            v = (o[0] / 255, o[1] / 255, o[2] / 255, 1.0)
            for i in range(4):
                for j in range(4):
                    a[i][j] += v[i] * v[j]
                for c in range(3):
                    b[i][c] += v[i] * p[c] / 255
        m = [round(min(16.0, max(-16.0, x)), 4) for row in solve(a, b) for x in row]
    return m


def recipe_by_regions(a, h, orig, painted, w, height, k):
    mw, mh, mask = load_rgba(a.mask)
    if (mw, mh) != (w, height):
        sys.exit(f"make_recipe: the mask is {mw}x{mh}, the painted texture {w}x{height}")
    paint = {int(x) for x in a.paint.split(",")} if a.paint else set()
    regions = {}
    for i in range(w * height):
        regions.setdefault(mask[i * 4], []).append(i)
    rgb = lambda img, i: (img[i * 4], img[i * 4 + 1], img[i * 4 + 2])
    recolour = []
    for region in sorted(set(regions) - {0} - paint):
        pairs = [(rgb(orig, i), rgb(painted, i)) for i in regions[region]]
        m = fit(pairs)
        off = sum(abs(x - y) for o, p in pairs for x, y in zip(matrix_apply(m, o), p)) / (3 * len(pairs))
        print(f"make_recipe: region {region}: {len(pairs)} texels, mean difference {off:.2f} of 255")
        recolour.append({"region": region, "matrix": m})
    os.makedirs(a.out, exist_ok=True)
    names = {"mask": f"{h}.mask.png"}
    # (the region numbers alone, whatever else the mask given held)
    images = {"mask": b"".join(bytes((mask[i * 4], 0, 0, 255)) for i in range(w * height))}
    if paint:
        names["overlay"] = f"{h}.overlay.png"
        images["overlay"] = b"".join(painted[i * 4:i * 4 + 3] + b"\xff" if mask[i * 4] in paint else b"\0\0\0\0" for i in range(w * height))
    for what, img in images.items():
        with open(os.path.join(a.out, names[what]), "wb") as f:
            f.write(png.write(w, height, [img[y * w * 4:(y + 1) * w * 4] for y in range(height)], 6))
        if load_rgba(os.path.join(a.out, names[what]))[2] != img:
            sys.exit(f"make_recipe: {names[what]} reads back differently")
    entry = dict(names)
    if recolour:
        entry["recolour"] = recolour
    if k > 1:
        entry.update(scale=k, filter="bilinear")
    return entry


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--texture", required=True, help="the original texture's hash, 16 hex digits")
    ap.add_argument("--original", required=True)
    ap.add_argument("--painted", required=True)
    ap.add_argument("--out", required=True, help="the skin's folder: <mod>/skins/<id>")
    ap.add_argument("--mask", help="the regions (red channel): a recipe of colour changes, that can be shared")
    ap.add_argument("--paint", help="with --mask: the regions painted anew, comma separated, kept as a picture")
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
    if a.paint and not a.mask:
        ap.error("--paint goes with --mask")
    orig, ow, oh = (smooth if a.mask else upscale)(ow, oh, orig, k), pw, ph
    if orig == painted:
        print("make_recipe: the painted texture is the original: nothing to do", file=sys.stderr)
        return 1

    diff_name = f"{h}.diff.png"
    if a.mask:
        entry = recipe_by_regions(a, h, orig, painted, ow, oh, k)
    else:
        os.makedirs(a.out, exist_ok=True)
        diff = make_diff(orig, painted)
        rows = [diff[y * ow * 4:(y + 1) * ow * 4] for y in range(oh)]
        with open(os.path.join(a.out, diff_name), "wb") as f:
            f.write(png.write(ow, oh, rows, 6))
        entry = {"diff": diff_name}
        if k > 1:
            entry["scale"] = k

    sj = os.path.join(a.out, "skin.json")
    skin = {}
    if os.path.exists(sj):
        with open(sj, encoding="utf-8") as f:
            skin = json.load(f)
    for key, val in (("name", a.name), ("author", a.author), ("character", a.character), ("game", a.game),
                     ("slot_default", a.slot)):
        if val is not None:
            skin[key] = val
    skin.setdefault("textures", {})[h] = entry
    with open(sj, "w", encoding="utf-8") as f:
        json.dump(skin, f, indent=2)
        f.write("\n")

    if a.mask:
        print(f"make_recipe: {sj}: texture {h} by regions ({ow}x{oh})")
        return 0

    # read back: the recipe on the original gives the painted texture
    dw, dh, back = load_rgba(os.path.join(a.out, diff_name))
    if (dw, dh) != (ow, oh) or apply_diff(orig, back) != painted:
        print("make_recipe: the written diff does not give the painted texture back", file=sys.stderr)
        return 1
    print("make_recipe: a diff shows the original's drawing: for this computer only, never share it (--mask makes one to share)", file=sys.stderr)
    print(f"make_recipe: {sj}: texture {h} as {diff_name} ({ow}x{oh}{f', the original x{k}' if k > 1 else ''}), checked")
    return 0


if __name__ == "__main__":
    sys.exit(main())
