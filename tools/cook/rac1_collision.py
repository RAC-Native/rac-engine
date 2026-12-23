#!/usr/bin/env python3
"""rac1's level collision (data.wad's collision block) as cells to edit, and written back into data.wad.

The formats are rac1-native-game's at 39677a71:
- data.wad: src/formats/level_file.h (LevelFileHeader: eleven parts; the asset index, part 2; the asset data, part 10, one
  WAD-compressed block). The collision block is the asset data's from the index's +0x14 up to the next start the index
  names (src/formats/level_collision.cpp `collision_span`).
- the collision block: level_collision.cpp `read_grid` / `read_cell` / `read_hero_groups`: a head (the grid's offset, the
  hero groups' offset), the grid (z rows of y rows of x cells, each cell 4 units on a side), each cell its points (one word:
  x, y in 1/16, z in 1/64, from the cell's centre), its faces (three point indices and the surface type; the first `quads`
  of them a fourth point, one byte each at the end).
- the layout written: src/setup/level_compose.cpp `build_collision` (the composer's: the head at 0, the grid at 0x40, the
  z table, the z rows, the y rows, the cells 16-aligned), with the cells' quads kept; a face added to the cells it reaches
  as the composer adds one (`tri_box`, the cell's box widened to 2.01).
- the tie classes' points: src/formats/level_mesh.cpp `decode_tie` and tie_packet.cpp (the most detailed LOD's packets,
  each corner x y z in 1/1024 of the class's scale).

The ties' collision is baked into the level's: a tie instance's faces are the collision faces whose points all lie on its
class's points placed by its matrix. `move_tie_collision` takes those faces out and puts them back where the tie's new
matrix places them. The block is written in its own room (it must not grow: the asset data's blocks after it, and the
game's memory after the asset data, stay where they are), the asset data packed again (rac1's packer:
rac3_gameplay.wad_compress) into data.wad's part 10, whose sizes (the part's, the index's +0x88 / +0x8c) are written.
"""

import math
import struct
import sys

import rac3_gameplay


def _i32(b, at):
    return struct.unpack_from("<i", b, at)[0]


# ---- data.wad ----

class DataWad:
    """A level's data.wad: its parts, its asset index and its asset data (unpacked)."""

    def __init__(self, raw):
        self.raw = bytes(raw)
        if _i32(self.raw, 0) == 48:  # (an outer head: level_core.cpp `level_file_body`; the disc's levels have none)
            raise ValueError("data.wad with an outer head: not handled")
        self.parts = [struct.unpack_from("<2i", self.raw, 8 * i) for i in range(11)]
        at, n = self.parts[2]
        self.index = bytearray(self.raw[at:at + n])
        at, n = self.parts[10]
        self.data = bytearray(rac3_gameplay.wad_decompress(self.raw[at:at + n]))

    def head(self, off):
        return _i32(self.index, off)

    def collision_span(self):
        """(start, size) of the collision block in the asset data (level_collision.cpp `collision_span`)."""
        h = self.head
        start = h(0x14)
        starts = [h(0x08), h(0x0c), h(0x10), start, h(0x60), h(0x8c)]
        for count_at, stride in ((0x18, 0x20), (0x20, 0x20), (0x28, 0x30)):
            n, at = h(count_at), h(count_at + 4)
            if at > 0 and n > 0:
                starts += [_i32(self.index, at + stride * k) for k in range(n) if at + stride * k + 4 <= len(self.index)]
        if h(0xb4) > 0:
            starts.append(h(0xb4))
        if h(0x78) > 0:
            starts += [_i32(self.index, h(0x78) + 4 * k) for k in range(256)]
        if h(0x84) > 0 and h(0x80) > 0:
            starts += [_i32(self.index, h(0x84) + 16 * k) for k in range(h(0x80))]
        nxt = min(s for s in starts if s > start)
        return start, nxt - start

    def tie_class_points(self):
        """class id -> the points of its most detailed LOD, in the class's own frame."""
        h = self.head
        n, at = h(0x20), h(0x24)
        rows = [struct.unpack_from("<2i", self.index, at + 0x20 * k) for k in range(n)]
        starts = sorted(set([h(0x08), h(0x0c), h(0x10), h(0x14), h(0x60), h(0x8c)] +
                            [_i32(self.index, h(c + 4) + s * k) for c, s in ((0x18, 0x20), (0x20, 0x20), (0x28, 0x30))
                             for k in range(h(c)) if h(c + 4) > 0]))
        out = {}
        for data_at, cid in rows:
            if data_at <= 0:
                continue
            end = next((s for s in starts if s > data_at), len(self.data))
            out[cid] = _tie_points(bytes(self.data[data_at:end]))
        return out

    def with_data(self, data, collision_at=None):
        """The file with the asset data `data`, packed again in part 10's room (the index's +0x14 `collision_at`)."""
        at, _ = self.parts[10]
        packed = rac3_gameplay.wad_compress(bytes(data))
        if at + len(packed) > len(self.raw):
            raise ValueError(f"the asset data packs to {len(packed)} bytes: past the file's end ({len(self.raw) - at})")
        if rac3_gameplay.wad_decompress(packed) != bytes(data):
            raise ValueError("the asset data does not unpack back")
        out = bytearray(self.raw[:at]) + packed
        out += bytes(len(self.raw) - len(out))
        struct.pack_into("<i", out, 8 * 10 + 4, len(packed))
        ia = self.parts[2][0]
        struct.pack_into("<ii", out, ia + 0x88, len(packed), len(data))
        if collision_at is not None:
            struct.pack_into("<i", out, ia + 0x14, collision_at)
        return bytes(out)


def _tie_points(cls):
    """A tie class's points (level_mesh.cpp `decode_tie`, tie_packet.cpp `corners_by_slot`): every corner of the LOD 0
    packets (16-byte dinky corners, then 24-byte fat ones), x y z * scale / 1024."""
    if len(cls) < 0x70:
        return []
    scale = struct.unpack_from("<f", cls, 0x40)[0]
    table = _i32(cls, 0)
    pts = set()
    for p in range(cls[0x20]):
        entry = table + 16 * p
        if entry + 16 > len(cls):
            break
        data_at = table + _i32(cls, entry)
        if data_at + 0x2c > len(cls):
            continue
        block_at, block_size = data_at + cls[entry + 8] * 16, cls[entry + 9] * 16
        dinky = (cls[data_at + 0x28] - 4) // 2
        if dinky < 0 or block_at + block_size > len(cls):
            continue
        for i in range(dinky):
            pts.add(struct.unpack_from("<3h", cls, block_at + 16 * i))
        fat_at = block_at + 16 * dinky
        for i in range((block_at + block_size - fat_at) // 24):
            pts.add(struct.unpack_from("<3h", cls, fat_at + 24 * i + 8))
    k = scale / 1024.0
    return [(x * k, y * k, z * k) for x, y, z in pts]


# ---- the collision block ----

def _point(w, c):
    x = ((w & 0x3ff) ^ 0x200) - 0x200
    y = (((w >> 10) & 0x3ff) ^ 0x200) - 0x200
    z = (((w >> 20) & 0xfff) ^ 0x800) - 0x800
    return (c[0] + x / 16.0, c[1] + y / 16.0, c[2] + z / 64.0)


def _word(p, c):
    qx, qy, qz = (round((p[0] - c[0]) * 16.0), round((p[1] - c[1]) * 16.0), round((p[2] - c[2]) * 64.0))
    if abs(qx) > 511 or abs(qy) > 511 or abs(qz) > 2047:
        raise ValueError("a collision point past its cell's reach")
    return (qx & 0x3ff) | (qy & 0x3ff) << 10 | (qz & 0xfff) << 20


def _centre(key):
    z, y, x = key
    return (x * 4.0 + 2.0, y * 4.0 + 2.0, z * 4.0 + 2.0)


class Collision:
    """The block's cells: (z, y, x) -> [points (words), faces ([a, b, c, type] or [a, b, c, type, d] for a quad)], and the
    hero groups' bytes (kept as they are)."""

    def __init__(self, block):
        self.block = bytes(block)
        self.edited = False
        b = self.block
        grid, heroes = _i32(b, 0), _i32(b, 4)
        self.hero_bytes = b[heroes:] if heroes > 0 else b""
        self.cells = {}
        z0, zn = struct.unpack_from("<hH", b, grid)
        for zi in range(zn):
            zrel = struct.unpack_from("<H", b, grid + 4 + 2 * zi)[0]
            if zrel == 0:
                continue
            zrow = grid + zrel * 4
            y0, yn = struct.unpack_from("<hH", b, zrow)
            for yi in range(yn):
                yrel = struct.unpack_from("<I", b, zrow + 4 + 4 * yi)[0]
                if yrel == 0:
                    continue
                yrow = grid + yrel
                x0, xn = struct.unpack_from("<hH", b, yrow)
                for xi in range(xn):
                    crel = struct.unpack_from("<I", b, yrow + 4 + 4 * xi)[0] >> 8
                    if crel == 0:
                        continue
                    at = grid + crel
                    nf, npt, nq = struct.unpack_from("<HBB", b, at)
                    pts = list(struct.unpack_from(f"<{npt}I", b, at + 4))
                    p = at + 4 + 4 * npt
                    faces = [list(b[p + 4 * i:p + 4 * i + 4]) for i in range(nf)]
                    p += 4 * nf
                    for i in range(min(nq, nf)):
                        faces[i].append(b[p + i])
                    self.cells[(z0 + zi, y0 + yi, x0 + xi)] = [pts, faces]

    def faces(self):
        """Every face once, in the game's coordinates: (points, type), a quad's four points."""
        seen, out = set(), []
        for key, (pts, faces) in self.cells.items():
            c = _centre(key)
            for f in faces:
                ps = tuple(_point(pts[i], c) for i in (f[:3] + f[4:5]))
                k = (tuple(tuple(round(v * 64) for v in p) for p in ps), f[3])
                if k not in seen:
                    seen.add(k)
                    out.append((ps, f[3]))
        return out

    def take_faces(self, on):
        """Take out every face whose points all satisfy `on(point)`; returns them once each ((points, type): three
        points, or four for a quad), in the game's turn."""
        seen, out = set(), []
        for key, cell in self.cells.items():
            pts, faces = cell
            c = _centre(key)
            keep = []
            for f in faces:
                ps = [_point(pts[i], c) for i in (f[:3] + f[4:5])]
                if not all(on(p) for p in ps):
                    keep.append(f)
                    continue
                k = (tuple(tuple(round(v * 64) for v in p) for p in ps), f[3])
                if k not in seen:
                    seen.add(k)
                    out.append((tuple(ps), f[3]))
            if len(keep) != len(faces):
                cell[1] = keep
                self.edited = True
        return out

    def add_face(self, face, type_):
        """A face (three points, or four for a quad; the game's turn) into every cell it reaches (level_compose.cpp
        `build_collision`: the cells its triangles' boxes touch; a quad's triangles a b c and a c d)."""
        tris = [face[:3]] + ([(face[0], face[2], face[3])] if len(face) == 4 else [])
        tri = face
        lo = [math.floor((min(p[l] for p in tri) - 0.01) / 4.0) for l in range(3)]
        hi = [math.floor((max(p[l] for p in tri) + 0.01) / 4.0) for l in range(3)]
        if min(lo) < 0:
            raise ValueError("a collision face below 0: the game's grid starts at 0")
        for z in range(lo[2], hi[2] + 1):
            for y in range(lo[1], hi[1] + 1):
                for x in range(lo[0], hi[0] + 1):
                    c = (x * 4.0 + 2.0, y * 4.0 + 2.0, z * 4.0 + 2.0)
                    if not any(_tri_box(t, c, 2.01) for t in tris):
                        continue
                    pts, faces = self.cells.setdefault((z, y, x), [[], []])
                    idx = []
                    for p in tri:
                        w = _word(p, c)
                        if w not in pts:
                            pts.append(w)
                        idx.append(pts.index(w))
                    if len(set(idx)) < len(idx):
                        continue
                    if len(pts) > 255:
                        raise ValueError(f"over 255 points in the collision cell at ({x * 4}, {y * 4}, {z * 4})")
                    faces.append(idx[:3] + [type_] + idx[3:])
        self.edited = True

    def encode(self, size=None):
        """The block: the original's bytes when nothing was edited; else laid out as the composer lays one out (quads
        kept), the hero groups after the cells, zeros up to `size`. Its room is the original's (the blocks after it and
        the game's memory after the asset data stay where they are), so what the game never reads is left out: points
        no face uses, a face listed twice in a cell (the same points in the same order, the same type: tested twice
        by the game), an empty hero groups' list's padding (its count and 12 bytes kept)."""
        if not self.edited:
            return self.block
        grid = {}
        for key in sorted(self.cells):
            pts, faces = self.cells[key]
            seen, once = set(), []
            for f in faces:
                k = tuple(f)  # (exactly the same: a quad's rotation is another pair of triangles, a b c and a c d)
                if k not in seen:
                    seen.add(k)
                    once.append(f)
            faces = once
            if not faces:
                continue
            used = sorted({i for f in faces for i in (f[:3] + f[4:5])})
            remap = {o: n for n, o in enumerate(used)}
            quads = [f for f in faces if len(f) == 5]
            tris = [f for f in faces if len(f) == 4]
            cell = ([pts[i] for i in used], [[remap[i] for i in f[:3]] + [f[3]] + [remap[f[4]] for _ in f[4:5]] for f in quads + tris])
            z, y, x = key
            grid.setdefault(z, {}).setdefault(y, {})[x] = cell
        g = bytearray()

        def put(at, fmt, *v):
            n = struct.calcsize(fmt)
            if at + n > len(g):
                g.extend(bytes(at + n - len(g)))
            struct.pack_into(fmt, g, at, *v)

        al = lambda v, a: (v + a - 1) & ~(a - 1)
        zs = sorted(grid)
        z0, zn = zs[0], zs[-1] - zs[0] + 1
        put(0, "<hH", z0, zn)
        at = al(4 + 2 * zn, 4)
        zrow = {}
        for z in zs:
            ys = sorted(grid[z])
            zrow[z] = at
            if at // 4 > 0xffff:
                raise ValueError("the collision's grid is too large")
            put(4 + 2 * (z - z0), "<H", at // 4)
            put(at, "<hH", ys[0], ys[-1] - ys[0] + 1)
            at = al(at + 4 + 4 * (ys[-1] - ys[0] + 1), 4)
        yrow = {}
        for z in zs:
            ys = sorted(grid[z])
            for y in ys:
                xs = sorted(grid[z][y])
                yrow[(z, y)] = at
                put(zrow[z] + 4 + 4 * (y - ys[0]), "<I", at)
                put(at, "<hH", xs[0], xs[-1] - xs[0] + 1)
                at = al(at + 4 + 4 * (xs[-1] - xs[0] + 1), 4)
        for z in zs:
            for y in sorted(grid[z]):
                xs = sorted(grid[z][y])
                for x in xs:
                    pts, faces = grid[z][y][x]
                    nq = sum(1 for f in faces if len(f) == 5)
                    at = al(at, 16)
                    n = 4 + 4 * len(pts) + 4 * len(faces) + nq
                    if at > 0xffffff:
                        raise ValueError("the collision is too large (past 16 MB)")
                    put(yrow[(z, y)] + 4 + 4 * (x - xs[0]), "<I", at << 8 | ((n + 15) // 16))
                    put(at, "<HBB", len(faces), len(pts), nq)
                    p = at + 4
                    for w in pts:
                        put(p, "<I", w)
                        p += 4
                    for f in faces:
                        put(p, "<4B", *f[:4])
                        p += 4
                    for f in faces[:nq]:
                        put(p, "<B", f[4])
                        p += 1
                    at += n
        at = al(at, 16)
        g.extend(bytes(at - len(g)))
        heroes = self.hero_bytes
        if len(heroes) >= 0x10 and _i32(heroes, 0) <= 0:
            heroes = heroes[:0x10]
        out = bytearray(0x40)
        struct.pack_into("<ii", out, 0, 0x40, (0x40 + at) if heroes else 0)
        out += g + heroes
        if size is not None:
            if len(out) > size:
                raise ValueError(f"the edited collision is {len(out)} bytes: past its block's {size}")
            out += bytes(size - len(out))
        return bytes(out)


def _tri_box(t, c, h):
    """A triangle against an axis-aligned box (level_compose.cpp `tri_box`: the box's axes, the normal, the nine edge
    crosses)."""
    v = [[t[i][l] - c[l] for l in range(3)] for i in range(3)]
    for l in range(3):
        if min(p[l] for p in v) > h or max(p[l] for p in v) < -h:
            return False
    e = [[v[(i + 1) % 3][l] - v[i][l] for l in range(3)] for i in range(3)]

    def test(a):
        ps = [a[0] * p[0] + a[1] * p[1] + a[2] * p[2] for p in v]
        r = h * (abs(a[0]) + abs(a[1]) + abs(a[2]))
        return not (min(ps) > r or max(ps) < -r)

    n = [e[0][1] * e[1][2] - e[0][2] * e[1][1], e[0][2] * e[1][0] - e[0][0] * e[1][2], e[0][0] * e[1][1] - e[0][1] * e[1][0]]
    if not test(n):
        return False
    for i in range(3):
        for a in ([0, -e[i][2], e[i][1]], [e[i][2], 0, -e[i][0]], [-e[i][1], e[i][0], 0]):
            if not test(a):
                return False
    return True


# ---- ties ----

def _place(m, pos, p):
    return tuple(p[0] * m[0 + c] + p[1] * m[4 + c] + p[2] * m[8 + c] + pos[c] for c in range(3))


def _inverse_place(m, pos, q):
    """A point of the game back into the frame of the matrix `m` (its three rows) at `pos`."""
    a = [[m[r * 4 + c] for c in range(3)] for r in range(3)]  # q = p . a + pos
    d = [q[c] - pos[c] for c in range(3)]
    det = (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
           a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]))
    inv = [[(a[(j + 1) % 3][(i + 1) % 3] * a[(j + 2) % 3][(i + 2) % 3] - a[(j + 1) % 3][(i + 2) % 3] * a[(j + 2) % 3][(i + 1) % 3]) / det
            for j in range(3)] for i in range(3)]
    return tuple(sum(d[i] * inv[i][c] for i in range(3)) for c in range(3))


def tie_faces_on(points, matrix, position, tolerance=0.05):
    """`on(point)`: the point lies on one of the class's `points` placed by `matrix` / `position` (the collision's
    quantum: 1/16 in x and y, 1/64 in z)."""
    placed = {}
    for p in points:
        q = _place(matrix, position, p)
        placed.setdefault(tuple(math.floor(v) for v in q), []).append(q)

    def on(p):
        k = tuple(math.floor(v) for v in p)
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for q in placed.get((k[0] + dx, k[1] + dy, k[2] + dz), ()):
                        if max(abs(q[i] - p[i]) for i in range(3)) <= tolerance:
                            return True
        return False
    return on


def move_tie_collision(coll, points, before, after):
    """The faces of a tie (its class's `points`; `before` / `after`: (matrix, position)) taken out where it was and put
    back where it is. Returns the faces moved."""
    moved = coll.take_faces(tie_faces_on(points, *before))
    for face, type_ in moved:
        coll.add_face(tuple(_place(after[0], after[1], _inverse_place(before[0], before[1], p)) for p in face), type_)
    return moved


def copy_tie_collision(coll, points, like, at):
    """The faces of a tie (`like`: (matrix, position)) copied to another tie of its class (`at`), e.g. one added with
    `rac1_add_static`; the original's stay. Returns the faces copied."""
    faces = [(f, t) for f, t in coll.faces() if all(tie_faces_on(points, *like)(p) for p in f)]
    for face, type_ in faces:
        coll.add_face(tuple(_place(at[0], at[1], _inverse_place(like[0], like[1], p)) for p in face), type_)
    return faces


# The room a level's asset data has to grow (North American disc). The game unpacks it at a fixed address and lays
# the level's other memory (the texture remaps, the armor, the gameplay heap, the mobys last) after its end
# (level_setup.cpp level_setup_body: `end`, `after`). Each level's moby array ends where the game's log says
# (`[orig] level N started: ..., mobys X..Y`, rac1 39677a71, measured 2026-12-10); Quartu (level 15) ends highest,
# at 0x1f57cc0, so the game is known to run with its memory taken up to there. A level's asset data may grow by
# the distance from its own end to Quartu's, less a margin.
VANILLA_UNPACKED = (16766912, 23908288, 20684480, 22492032, 20755968, 24005248, 24708864, 20033152, 19630144, 20717504,
                    20509568, 23314432, 22259008, 23905536, 23768512, 24059968, 22441664, 20673088, 22639168)
MOBYS_END = (0x1858680, 0x1ed4580, 0x1d1ad80, 0x1f0ab40, 0x1bdd400, 0x1f41c80, 0x1f4a600, 0x1b61b40, 0x1bff840, 0x1cef6c0,
             0x1c23080, 0x1e4a100, 0x1ec93c0, 0x1f1a640, 0x1ecb600, 0x1f57cc0, 0x1e509c0, 0x1bc0140, 0x1f05ac0)
HIGHEST_END, MARGIN = 0x1f57cc0, 0x10000


def growth_room(level):
    """How many bytes level `level`'s asset data may grow past the disc's (0 for the fullest levels)."""
    return max(0, HIGHEST_END - MOBYS_END[level] - MARGIN)


def edit_data_wad(raw, edit, level=None, relocate=False):
    """data.wad with its collision edited by `edit(collision, data_wad)`. The block is laid out in its own room; when
    it does not fit there (or `relocate`), it goes to the end of the asset data instead (64-aligned, the index's +0x14
    pointing at it; the old place zeroed, unused), the asset data growing within `growth_room(level)`. A block already
    last is laid out again in place, at any size. The file keeps its size."""
    dw = DataWad(raw)
    start, size = dw.collision_span()
    coll = Collision(dw.data[start:start + size])
    info = edit(coll, dw)
    if not coll.edited and not relocate:
        return raw, info
    data = bytearray(dw.data)
    at = start
    if start + size == len(data):  # (already last: any size)
        block = coll.encode()
        data[start:] = block
    else:
        try:
            if relocate:
                raise ValueError("asked to")
            data[start:start + size] = coll.encode(size)
            return dw.with_data(data), info
        except ValueError as e:
            if "past its block" not in str(e) and str(e) != "asked to":
                raise
        block = coll.encode()
        data[start:start + size] = bytes(size)  # (the old place unused: zeros, which pack to almost nothing)
        at = (len(data) + 63) & ~63
        data += bytes(at - len(data)) + block
    if len(data) > dw.head(0x8c):
        if level is None:
            raise ValueError("the asset data grows: its level is needed to check the game's memory")
        if len(data) > VANILLA_UNPACKED[level] + growth_room(level):
            raise ValueError(f"the asset data grows to {len(data)} bytes: past level {level}'s room "
                             f"({VANILLA_UNPACKED[level]} + {growth_room(level)})")
    return dw.with_data(data, collision_at=at), info


def rac1_mod_files(assets, doc):
    """A rac1 mod's disc files for an edited gameplay document (rac1-to-json, the editor): {path under disc/: bytes}.
    The gameplay file (rac3_gameplay.rac1_disc_file) and its PAL twin (rac1_pal_disc_file); data.wad when a tie's
    collision moves: each tie of the disc's file is found in the document by its occlusion id (unique on 17 levels; on
    the two with repeats, Gemlik Base (13) and Quartu (15), by its class and order among them): one at another place has its faces
    moved (move_tie_collision), each further one with that id (a copy, rac3_gameplay.rac1_add_static) gets a copy of
    them (copy_tie_collision); ties without faces change nothing. A tie of the disc's missing from the document is
    refused (ties are not removed)."""
    import os
    level = doc["level"]
    files = dict([rac3_gameplay.rac1_disc_file(assets, doc), rac3_gameplay.rac1_pal_disc_file(assets, doc)])
    disc = rac3_gameplay.to_doc(rac3_gameplay.wad_decompress(rac3_gameplay.rac1_gameplay_packed(assets, level)), level, "rac1")
    old = [r for k, _, r in rac3_gameplay.instances(disc) if k == "tie"]
    new = [r for k, _, r in rac3_gameplay.instances(doc) if k == "tie"]
    by_id = {}
    for r in new:
        by_id.setdefault((r["occlusion_index"], r["class"]), []).append(r)
    taken, jobs = {}, []
    for r in old:
        key = (r["occlusion_index"], r["class"])
        k = taken.get(key, 0)
        here = by_id.get(key, [])
        if k >= len(here):
            raise ValueError(f"level {level}: tie class {r['class']} at {r['position']} is not in the document (ties are not removed)")
        taken[key] = k + 1
        was = (list(r["matrix"]), list(r["position"]))
        now = (list(here[k]["matrix"]), list(here[k]["position"]))
        if now != was:
            jobs.append(("move", r["class"], was, now))
    for key, here in by_id.items():
        olds = [r for r in old if (r["occlusion_index"], r["class"]) == key]
        if not olds:
            raise ValueError(f"level {level}: tie class {key[1]} with occlusion id {key[0]}: not a copy of one of the level's")
        for r in here[len(olds):]:
            jobs.append(("copy", key[1], (list(olds[0]["matrix"]), list(olds[0]["position"])),
                         (list(r["matrix"]), list(r["position"]))))
    if not jobs:
        return files
    path = os.path.join(assets, "disc", "levels", "level%02d" % level, "data.wad")
    with open(path, "rb") as f:
        raw = f.read()
    done = []

    def edit(coll, dw):
        points = dw.tie_class_points()
        for job, cls, was, now in jobs:
            if cls not in points:
                continue
            got = (move_tie_collision if job == "move" else copy_tie_collision)(coll, points[cls], was, now)
            done.append((job, cls, len(got)))
    out, _ = edit_data_wad(raw, edit, level=level)
    if out != raw:
        files["levels/level%02d/data.wad" % level] = out
    return files


def check(assets):
    """Every level's collision through the cells and back: the same faces, the block within its room."""
    import os
    bad = 0
    for level in range(19):
        p = os.path.join(assets, "disc", "levels", f"level{level:02d}", "data.wad")
        if not os.path.exists(p):
            continue
        dw = DataWad(open(p, "rb").read())
        start, size = dw.collision_span()
        coll = Collision(dw.data[start:start + size])
        coll.edited = True
        out = coll.encode()
        back = Collision(out)
        empty = lambda h: len(h) < 4 or _i32(h, 0) <= 0
        heroes = (empty(back.hero_bytes) and empty(coll.hero_bytes)) or back.hero_bytes == coll.hero_bytes
        same = sorted(coll.faces()) == sorted(back.faces()) and heroes
        fits = len(out) <= size
        bad += not (same and fits)
        print(f"{'ok  ' if same and fits else 'FAIL'}  level {level:2d}: {len(coll.cells)} cells, {len(coll.faces())} faces; "
              f"laid out again {len(out)} bytes of its {size}{'' if same else ', the faces differ'}")
    return bad


if __name__ == "__main__":
    sys.exit(1 if check(sys.argv[1]) else 0)
