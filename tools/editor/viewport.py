#!/usr/bin/env python3
"""tools/editor/viewport.py - the editor's viewport, its first form: a level seen from above, the world's shapes shaded
by their height under the entities' markers (docs/modding.md, section 7, "The viewport").

A scene is the world's discs (x, y, top z, radius, kind: from tools/cook/rac3_world.py for a RAC3 level) and the
entities' markers (from the editor's model: level_model or gameplay_model, so the marker of an edited entity is where
the edit put it). render() draws it into pixels with nothing but Python (a headless preview: tests, the setup, a
machine without a GPU); rac_editor.py draws the same scene on its canvas, live. The game drawing the level in edit mode
through rac::vk (section 7) replaces both later; the scene stays the editor's side of it.

    python3 tools/editor/viewport.py <source> <out.png> [--iso <RAC3 iso>] [--size N] [--select ID]
        <source>: a level.txt (its own ground drawn: its collision OBJ) or a RAC3 gameplay source (.json); --iso adds a
        RAC3 level's world (its "level" field's)
"""
import math
import os
import struct
import sys
import zlib

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
sys.path.insert(0, os.path.join(here, "..", "cook"))

MARKER = {"moby": (240, 170, 50), "object": (70, 170, 240), "hero": (60, 220, 100), "ship": (60, 220, 100),
          "checkpoint": (220, 70, 220), "entry": (220, 220, 70), "trigger": (230, 70, 70), "rail": (170, 170, 170),
          "path": (130, 200, 200), "tie": (110, 130, 150), "shrub": (80, 170, 80)}
GROUND = {"collision": (0.55, 0.50, 0.42), "tfrag": (0.55, 0.50, 0.42), "tie": (0.48, 0.52, 0.60), "shrub": (0.35, 0.55, 0.32)}
BACKGROUND = (28, 28, 34)
OUTLINED = {"tie", "shrub"}  # drawn as dots at their place, shaded by height: their extent is not known yet (below)
SELECTED = (255, 255, 255)


class Scene:
    def __init__(self):
        self.discs = []     # (x, y, top_z, r, kind)
        self.tris = []      # ((x, y, z) x 3, kind): a level's own ground (a level.txt's collision.obj)
        self.markers = []   # (x, y, z, kind, id)

    def bounds(self):
        """The ground's discs and the markers (the objects' outlines may reach far past the level: a sky, the sea)."""
        ground = [d for d in self.discs if d[4] not in OUTLINED] or self.discs
        pts = [(d[0] - d[3], d[1] - d[3]) for d in ground] + [(d[0] + d[3], d[1] + d[3]) for d in ground]
        if self.tris:  # (a level.txt's own ground: the view is its main part; its sections are worlds elsewhere)
            pts = [(p[0], p[1]) for t in self.tris for p in t[:3]]
        else:
            pts += [(m[0], m[1]) for m in self.markers]
        if not pts:
            return (-1.0, -1.0, 1.0, 1.0)
        return (min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts))

    def z_range(self):
        zs = [d[2] for d in self.discs] + [max(p[2] for p in t[:3]) for t in self.tris] or [0.0]
        return min(zs), max(zs)


def add_entities(scene, model, kinds=None):
    """The model's entities as markers (kinds: only these; RAC3's ties and shrubs are discs, not markers)."""
    for e in model.entities():
        if kinds is not None and e.kind not in kinds:
            continue
        p = e.position()
        if p is not None:
            scene.markers.append((p[0], p[1], p[2], e.kind, e.id))


def add_rac3_world(scene, model, world):
    """A RAC3 level's world: the terrain's spheres (tfrags: x y z r, measured in the same units as the mobys' positions),
    and each tie and shrub at its place. Their extent is not drawn: the class's sphere (+0x50 / +0x00) carried by the
    instance's matrix gives radii of 30 to 200 units on level 1, where the terrain's chunks are 9 to 20, so its units or
    a scale (the class's +0x40?) are not understood yet; a dot does not claim what is not known."""
    for x, y, z, r in world.tfrags:
        scene.discs.append((x, y, z + r * 0.25, r, "tfrag"))  # (a terrain chunk's sphere is mostly air above it)
    for e in model.entities():
        if e.kind in ("tie", "shrub") and e.record.get("class") in (world.tie_classes if e.kind == "tie" else world.shrub_classes):
            x, y, z = e.position()
            scene.discs.append((x, y, z, 0.0, e.kind))


def render(scene, size=768, bounds=None, selected=None):
    """The scene from above into size x size RGB pixels (bytes, rows top to bottom): discs lowest first, each shaded by
    its top's height; markers over them. Returns (pixels, to_pixel) with to_pixel(x, y) -> (px, py)."""
    x0, y0, x1, y1 = bounds or scene.bounds()
    span = max(x1 - x0, y1 - y0, 1e-3) * 1.04
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    k = size / span

    def to_pixel(x, y):
        return (size / 2 + (x - cx) * k, size / 2 - (y - cy) * k)

    pix = bytearray(bytes(BACKGROUND) * (size * size))
    zlo, zhi = scene.z_range()
    zspan = max(zhi - zlo, 1e-3)
    def colour(top, kind):
        shade = 0.35 + 0.65 * min(max((top - zlo) / zspan, 0.0), 1.0)
        return bytes(min(255, int(255 * c * shade)) for c in GROUND.get(kind, (0.5, 0.5, 0.5)))

    def put(px, py, rgb):
        if 0 <= px < size and 0 <= py < size:
            at = (py * size + px) * 3
            pix[at:at + 3] = rgb

    ground = sorted((d for d in scene.discs if d[4] not in OUTLINED), key=lambda d: d[2])
    rings = sorted((d for d in scene.discs if d[4] in OUTLINED), key=lambda d: d[2])
    if ground:
        zlo, zhi = min(d[2] for d in ground), max(d[2] for d in ground)
    zspan = max(zhi - zlo, 1e-3)
    for tri in sorted(scene.tris, key=lambda t: max(p[2] for p in t[:3])):  # (lowest first: what is above covers it)
        rgb = colour(max(p[2] for p in tri[:3]), tri[3])
        pts = [to_pixel(p[0], p[1]) for p in tri[:3]]
        ya, yb = max(0, int(min(p[1] for p in pts))), min(size - 1, int(max(p[1] for p in pts)))
        for row in range(ya, yb + 1):
            yc = row + 0.5
            xs = []
            for k in range(3):
                (x0, y0), (x1, y1) = pts[k], pts[(k + 1) % 3]
                if (y0 <= yc < y1) or (y1 <= yc < y0):
                    xs.append(x0 + (yc - y0) * (x1 - x0) / (y1 - y0))
            if len(xs) >= 2:
                xa, xb = max(0, int(min(xs) + 0.5)), min(size - 1, int(max(xs) - 0.5))
                if xb >= xa:
                    at = (row * size + xa) * 3
                    pix[at:at + (xb - xa + 1) * 3] = rgb * (xb - xa + 1)
    for x, y, top, r, kind in ground:
        rgb = colour(top, kind)
        px, py = to_pixel(x, y)
        rp = max(r * k, 0.75)
        ya, yb = max(0, int(py - rp)), min(size - 1, int(py + rp))
        for row in range(ya, yb + 1):
            dy = row + 0.5 - py
            half = rp * rp - dy * dy
            if half < 0:
                continue
            h = math.sqrt(half)
            xa, xb = max(0, int(px - h)), min(size - 1, int(px + h))
            if xb >= xa:
                at = (row * size + xa) * 3
                pix[at:at + (xb - xa + 1) * 3] = rgb * (xb - xa + 1)
    for x, y, top, r, kind in rings:
        rgb = colour(top, kind)
        px, py = to_pixel(x, y)
        put(int(px), int(py), rgb)
        put(int(px) + 1, int(py), rgb)
    for x, y, z, kind, eid in scene.markers:
        px, py = to_pixel(x, y)
        colour = bytes(SELECTED if eid == selected else MARKER.get(kind, (200, 200, 200)))
        half = 3 if eid == selected else 1
        for row in range(int(py) - half, int(py) + half + 1):
            if 0 <= row < size:
                xa, xb = max(0, int(px) - half), min(size - 1, int(px) + half)
                if xb >= xa:
                    at = (row * size + xa) * 3
                    pix[at:at + (xb - xa + 1) * 3] = colour * (xb - xa + 1)
    return bytes(pix), to_pixel


def png(width, height, rgb):
    """RGB pixels as a PNG file's bytes (zlib alone)."""
    raw = b"".join(b"\x00" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def scene_for(path, iso=None):
    """The scene of a level source: its entities, and with a RAC3 disc its level's world. (model, scene)"""
    import level_model
    model = level_model.open_model(path)
    scene = Scene()
    if iso is not None:
        import rac3_world
        level = model.doc.get("level")
        if level is None:
            raise ValueError("the gameplay source names no level")
        add_rac3_world(scene, model, rac3_world.read_world(iso, level))
        add_entities(scene, model, kinds={"moby"})
    else:
        if hasattr(model, "doc") and "entries" in model.doc:
            add_level_ground(scene, model, os.path.dirname(os.path.abspath(path)))
        add_entities(scene, model)
    return model, scene


def add_level_ground(scene, model, level_dir):
    """A level.txt's own ground: its collision OBJ (main's `collision <file>`, default collision.obj), with its `up` and
    `scale` (rac1-native-game docs/mods.md, "Level mods"). Its `offset` is added to the OBJ files and to level.txt's
    coordinates alike (mods.md), so it is left out of both here: the picture is the same."""
    import models
    words = {e["key"]: e["args"] for e in model.doc["entries"] if "key" in e and "body" not in e}
    path = os.path.join(level_dir, (words.get("collision") or ["collision.obj"])[0])
    if not os.path.exists(path):
        return
    up_y = (words.get("up") or ["z"])[0] == "y"
    k = float((words.get("scale") or ["1"])[0])
    for t in models.triangles(path):
        pts = []
        for c in t:
            x, y, z = c[0]
            if up_y:
                x, y, z = x, -z, y
            pts.append((x * k, y * k, z * k))
        scene.tris.append((pts[0], pts[1], pts[2], "collision"))


def main(argv):
    args = argv[1:]
    opts = {}
    while len(args) > 2 and args[-2].startswith("--"):
        opts[args[-2]] = args[-1]
        args = args[:-2]
    if len(args) != 2:
        print(__doc__.strip().split("\n\n")[-1], file=sys.stderr)
        return 2
    size = int(opts.get("--size", 768))
    _, scene = scene_for(args[0], opts.get("--iso"))
    pix, _ = render(scene, size, selected=int(opts["--select"]) if "--select" in opts else None)
    with open(args[1], "wb") as f:
        f.write(png(size, size, pix))
    print(f"{args[1]}: {len(scene.discs)} shapes, {len(scene.tris)} triangles, {len(scene.markers)} markers, {size} x {size}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
