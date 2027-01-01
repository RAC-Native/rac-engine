"""Window-independent steps shared by the skin maker and its command line."""
import json
import re
import struct
import zlib
from dataclasses import dataclass
from pathlib import Path

import make_recipe as recipe
from rac1_textures import PARTS, original, regions


NOTE = ("Each region gets one colour change. Wear marks, metal shine and other fine details may fade. "
        "Your local PNG mod keeps every detail.")
LEGEND = "Black matches. Brighter spots show larger differences, including opacity."


def save_original(assets, character, part, path):
    image = original(assets, PARTS[character][part])
    with Path(path).open("xb") as f:
        f.write(encode(*image))


def read_png(data):
    try:
        if data.startswith(recipe.png.SIGNATURE) and len(data) >= 24:
            if max(struct.unpack_from(">II", data, 16)) > 2048:
                raise ValueError("This tool supports textures up to 2048 × 2048.")
        info = recipe.png.read(data)
        if info["trns"] and info["type"] in (0, 2):
            raise ValueError("Export this transparent PNG as 8-bit RGBA.")
        w, h = info["width"], info["height"]
        rgba = b"".join(recipe.png.rgba_rows(info))
        if not w or not h or len(rgba) != w*h*4:
            raise ValueError("Incomplete PNG")
        return w, h, rgba
    except (IndexError, KeyError, TypeError, struct.error, zlib.error) as error:
        raise ValueError("Cannot read this PNG. Try exporting as 8-bit RGBA.") from error


def encode(w, h, pixels, channels=4):
    stride = w * channels
    return recipe.png.write(w, h, (pixels[i:i+stride] for i in range(0, len(pixels), stride)),
                            {1: 0, 4: 6}[channels])


def custom_mask(path, w, h):
    mw, mh, rgba = read_png(Path(path).read_bytes())
    if (mw, mh) != (w, h):
        raise ValueError(f"Use a {w} × {h} mask to match the painting.")
    ids = rgba[::4]
    if not any(ids) or len(set(ids)) > 32 or any(
            a != 255 or not (g == b == 0 or r == g == b) for r, g, b, a in struct.iter_unpack("4B", rgba)):
        raise ValueError("Draw flat opaque shapes in grey or red only, up to 32 values. Black stays unchanged.")
    return ids


def solve_row(samples, prior, pull):
    # Normal equations with a small pull toward the prior for flat areas.
    a = [[pull if i == j else 0. for j in range(4)] for i in range(4)]
    b = [[x * pull] for x in prior]
    for v, target in samples:
        for i in range(4):
            for j in range(4):
                a[i][j] += v[i] * v[j]
            b[i][0] += v[i] * target
    return recipe.solve(a, b)[0]


def refine(row, samples):
    """For near-exact recolours, fit the rounding intervals of 8-bit PNG.

    Move toward the nearest edge of each violated interval. The extremes
    0 and 255 only have one edge because the engine clamps before rounding.
    """
    for _ in range(12):
        violations = []
        for (r, g, b), y in samples:
            d = r*row[0] + g*row[1] + b*row[2] + 255*row[3] - y
            if (d > .499 and y < 255) or (d < -.499 and y > 0):
                if abs(d) > 2:
                    return row
                violations.append(((r, g, b, 255), (.499 if d > 0 else -.499) - d))
        if not violations:
            break
        step = solve_row(violations, [0.]*4, .01)
        row = [x+y for x, y in zip(row, step)]
    return [round(x, 7) for x in row]


def precise_fit(pairs):
    """Also try fitting unclipped colours with little regularisation.

    Saturated channels give only bounds. Compare each candidate after clamping
    and rounding, keeping the robust fit on noisy or underdetermined regions.
    """
    default = recipe.fit(pairs)
    result = []
    for c in range(3):
        row = default[c*4:c*4+4]
        interior = [(o, p[c]) for o, p in pairs if 0 < p[c] < 255]
        if len(interior) >= 8:
            samples = (((r, g, b, 255), y) for (r, g, b), y in interior)
            candidate = [round(x, 6) for x in solve_row(samples, row, 1e-8 * 255**2)]

            def error(m):
                x, y, z, t = m
                return sum(abs(max(0, min(255, int(x*r + y*g + z*b + t*255 + .5))) - p[c])
                           for (r, g, b), p in pairs)

            refined = refine(candidate, sorted({(o, p[c]) for o, p in pairs}))
            # Simple colour operations often have short decimal coefficients.
            rounded = [round(x, 3) for x in refined]
            row = min((m for m in (rounded, refined, candidate, row) if max(map(abs, m)) <= 16), key=error)
        result.extend(row)
    return result


def matrices(base, painted, mask):
    # Bound the solver's memory even for an 8x skin. Sample each region
    # independently so small islands are represented at every scale.
    samples = {}
    counts = {}
    for i, region in enumerate(mask):
        if not region:
            continue
        count = counts.get(region, 0) + 1
        counts[region] = count
        pairs = samples.setdefault(region, [])
        at = i*4
        if count <= 24000:
            pairs.append((base[at:at+3], painted[at:at+3]))
        else:
            # Deterministic reservoir sampling.
            j = ((count * 2654435761) & 0xffffffff) * count >> 32
            if j < len(pairs):
                pairs[j] = (base[at:at+3], painted[at:at+3])
    return {r: precise_fit(pairs) for r, pairs in sorted(samples.items())}


def render(base, mask, transforms):
    output = bytearray(base)
    for i, region in enumerate(mask):
        if region:
            at = i*4
            output[at:at+3] = bytes(recipe.matrix_apply(transforms[region], base[at:at+3]))
    return bytes(output)


def compare(painted, rendered):
    heat = bytearray()
    total = alpha_total = 0
    for p, q in zip(struct.iter_unpack("4B", painted), struct.iter_unpack("4B", rendered)):
        r, g, b, a = (abs(u-v) for u, v in zip(p, q))
        total += r+g+b
        alpha_total += a
        delta = max(r, g, b, a)
        heat.extend((min(255, delta*8), min(255, delta*3), min(255, delta), 255))
    count = len(painted)//4
    return bytes(heat), total/(3*count), alpha_total/count


@dataclass
class Painting:
    key: str
    png: bytes
    width: int
    height: int
    painted: bytes
    source: bytes
    original_size: tuple

    def summary(self):
        w, h = self.original_size
        return f"Local mod available. For a recipe, use {w} × {h} or a whole multiple up to 8×."

    def pictures(self):
        return dict(original=(*self.original_size, self.source), painted=(self.width, self.height, self.painted))


@dataclass
class Preview(Painting):
    scale: int
    mask: bytes
    transforms: dict
    rendered: bytes
    heat: bytes
    difference: float
    alpha_difference: float

    def summary(self):
        def amount(value):
            return "less than 0.01" if 0 < value < .005 else f"{value:.2f}"
        message = f"Average colour difference of {amount(self.difference)} out of 255 per channel."
        if self.alpha_difference:
            message += f" Opacity differs by {amount(self.alpha_difference)} out of 255."
        return message

    def pictures(self):
        images = super().pictures()
        images.update(recipe=(self.width, self.height, self.rendered), difference=(self.width, self.height, self.heat))
        return images


def preview(assets, character, part, path, mask_path=None):
    key = PARTS[character][part]
    ow, oh, source = original(assets, key)
    data = Path(path).read_bytes()
    w, h, painted = read_png(data)
    k = w // ow
    if not 1 <= k <= 8 or (ow*k, oh*k) != (w, h):
        return Painting(key, data, w, h, painted, source, (ow, oh))
    mask = custom_mask(mask_path, w, h) if mask_path else regions(part, key, w, h)
    base = recipe.smooth(ow, oh, source, k)
    transforms = matrices(base, painted, mask)
    rendered = render(base, mask, transforms)
    heat, difference, alpha = compare(painted, rendered)
    return Preview(key, data, w, h, painted, source, (ow, oh), k, mask, transforms, rendered, heat, difference, alpha)


def export(folder, local, character, previews, name, author, eyes=""):
    folder = Path(folder)
    if not name.strip() or not author.strip() or not previews:
        raise ValueError("Choose a painting and enter a skin name and author.")
    if eyes and (character != "clank" or not re.fullmatch("#[0-9a-fA-F]{6}", eyes)):
        raise ValueError("For Clank's eyes, use six hex digits after # or leave blank.")
    if not re.fullmatch("[a-zA-Z0-9][a-zA-Z0-9_-]{0,63}", folder.name) or folder.name.lower() == "original":
        raise ValueError("Use a unique folder ID with letters, digits, - or _ (up to 64 characters).")
    if not local and any(not isinstance(p, Preview) for p in previews):
        raise ValueError("For a recipe, use the original dimensions or a whole multiple up to 8×.")
    textures = {}
    skin = dict(name=name.strip(), author=author.strip(), game="rac1",
                character="hero" if character == "ratchet" else "clank", textures=textures)
    if eyes:
        skin["eyes"] = eyes

    def write_json(path, obj):
        path.write_text(json.dumps(obj, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    # Always start empty. A contribution must never pick up an earlier local PNG.
    folder.mkdir(parents=True, exist_ok=False)
    dest = folder
    if local:
        dest = folder / "skins" / folder.name
        dest.mkdir(parents=True)
    for p in previews:
        if local:
            filename = p.key + ".png"
            (dest / filename).write_bytes(p.png)
            textures[p.key] = filename
        else:
            filename = p.key + ".mask.png"
            (dest / filename).write_bytes(encode(p.width, p.height, p.mask, 1))
            entry = dict(mask=filename, recolour=[dict(region=r, matrix=m) for r, m in p.transforms.items()])
            if p.scale > 1:
                entry.update(scale=p.scale, filter="bilinear")
            textures[p.key] = entry
    write_json(dest / "skin.json", skin)
    if local:
        write_json(folder / "mod.json", dict(name=skin["name"], version="1.0", author=skin["author"]))
