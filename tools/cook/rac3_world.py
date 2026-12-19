#!/usr/bin/env python3
"""tools/cook/rac3_world.py - what a RAC3 level's world occupies, read from the player's disc (read only): the bounding
spheres of its terrain (tfrags) and of its tie and shrub classes (docs/modding.md, section 7, "The viewport").

The editor's viewport draws the level from these until the game draws it (section 7's edit mode, through rac::vk): enough
to see where the ground, the buildings and the plants are and to place things on them, not the meshes. The layouts are
rac3-native-game's docs/formats/level-core.md: the LEVEL header's primary file, its head's ten byte ranges (range 1 the
core index, raw; range 9 core_data, WAD LZ); the index's +0x08 the tfrags in core_data (a table offset and a count, then
0x40-byte entries, the bounding sphere first: x y z r in 1/1024 units, as the moby positions are in units); +0x20 the tie
classes (32-byte records: the class's offset in core_data, its id; the class's bounding sphere at +0x50); +0x28 the shrub
classes (48-byte records; the sphere at +0x00). An instance's sphere is its class's carried by the instance's matrix
(the gameplay file's records: tools/cook/rac3_gameplay.py).

    python3 tools/cook/rac3_world.py info <iso> <level>      the counts and the world's extent
"""
import math
import struct
import sys

import rac3_gameplay as g

TFRAG_UNIT = 1024.0


def level_core(iso, level):
    """(core index bytes, core_data unpacked) of a level."""
    with open(iso, "rb") as f:
        toc = g.read_sectors(f, g.TOC_SECTOR, g.TOC_SIZE // g.SECTOR)
        entry = struct.unpack_from("<6I", toc, g.LEVEL_TABLE + 0x18 * level)
        if entry[2] == 0:
            raise ValueError(f"level {level}: an empty slot")
        head = struct.unpack_from("<24I", g.read_sectors(f, entry[2], 1))
        primary = g.read_sectors(f, head[1] + head[4], head[5])
    ranges = [struct.unpack_from("<2I", primary, 8 * i) for i in range(10)]
    index = primary[ranges[1][0]:ranges[1][0] + ranges[1][1]]
    data = g.wad_decompress(primary[ranges[9][0]:ranges[9][0] + ranges[9][1]])
    if struct.unpack_from("<I", index, 0x8c)[0] != len(data):
        raise ValueError(f"level {level}: core_data is {len(data)} bytes, the index says {struct.unpack_from('<I', index, 0x8c)[0]}")
    return index, data


class World:
    def __init__(self, tfrags, tie_classes, shrub_classes):
        self.tfrags = tfrags              # [(x, y, z, r)] in units
        self.tie_classes = tie_classes    # class id -> (x, y, z, r) in the class's space
        self.shrub_classes = shrub_classes


def read_world(iso, level):
    index, data = level_core(iso, level)
    tf = struct.unpack_from("<I", index, 0x08)[0]
    table, count = struct.unpack_from("<2I", data, tf)
    tfrags = [tuple(v / TFRAG_UNIT for v in struct.unpack_from("<4f", data, tf + table + k * 0x40)) for k in range(count)]

    def classes(word, rec_size, sphere_at):
        n, off = struct.unpack_from("<2I", index, word)
        out = {}
        for k in range(n):
            where, cid = struct.unpack_from("<2I", index, off + k * rec_size)
            if where:
                out[cid] = struct.unpack_from("<4f", data, where + sphere_at)
        return out

    return World(tfrags, classes(0x20, 32, 0x50), classes(0x28, 48, 0x00))


def instance_sphere(record, cls_sphere):
    """A tie's or shrub's sphere in the level, as if the class's sphere were in the class's own units: its centre and
    radius through the instance's matrix (three rows, then the position). Not used by the viewport: the radii it gives
    are 2 to 10 times the terrain's chunks (rac3_world.py's head); kept for the check that will settle the units."""
    m = record["matrix"]
    rows = [m[0:3], m[4:7], m[8:11]]
    cx, cy, cz, r = cls_sphere
    p = record["position"]
    centre = tuple(p[c] + cx * rows[0][c] + cy * rows[1][c] + cz * rows[2][c] for c in range(3))
    scale = max(math.sqrt(sum(v * v for v in row)) for row in rows)
    return centre + (r * scale,)


def main(argv):
    if len(argv) == 4 and argv[1] == "info":
        w = read_world(argv[2], int(argv[3]))
        xs = [t[0] for t in w.tfrags] or [0]
        ys = [t[1] for t in w.tfrags] or [0]
        print(f"level {argv[3]}: {len(w.tfrags)} tfrags, {len(w.tie_classes)} tie classes, {len(w.shrub_classes)} shrub "
              f"classes; the terrain from ({min(xs):.1f}, {min(ys):.1f}) to ({max(xs):.1f}, {max(ys):.1f})")
        return 0
    print(__doc__.strip().split("\n\n")[-1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
