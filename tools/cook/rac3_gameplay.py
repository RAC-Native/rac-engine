#!/usr/bin/env python3
"""tools/cook/rac3_gameplay.py - RAC3's level source: a level's gameplay file as a structured document and back, byte
for byte (docs/modding.md, section 8, "RAC3's level source").

RAC3 has no text level like rac1's level.txt: what a level places is in its gameplay file on the disc (the LEVEL
header's +0x20 file, WAD LZ; rac3-native-game docs/reversing/level_load.md section 2 and 4, languages.md section 5).
This reads it from the player's disc (read only, by sector, as the game does), unpacks it, and turns it into a document:

    {"format": "rac-gameplay-source", "game": "rac3", "version": 1, "level": L, "size": <bytes>,
     "header": [40 words],                      the file's head: offsets of its blocks (0: none)
     "regions": [ ... ]}                        the file from 0xa0 to its end, in order, each one of:
        {"at": off, "raw": "<base64>"}                                  a block not decoded (kept as its bytes)
        {"at": off, "instances": "moby"|"tie"|"shrub", "head": [4 words], "records": [...], "pad": "<base64>"}

A record keeps every word: the fields known by name (the class, the position, ...) and the others as "+0xNN": "hex".
Floats are written as numbers that read back to the same 32 bits (a NaN or an infinity as "f:hex"). The document read
back gives the file byte for byte (`check`, on every level of the disc). Edits change the fields; a block whose record
count changes moves the blocks after it, and the head's offsets are moved with them (whether the game reads a file so
moved is not proved yet: RAC3 has no mod loader to try it in).

The layouts were found on the NTSC-U disc (SCUS-97353) and hold on its 51 levels (`survey`): the head's words 0x30 /
0x34 the tie classes / instances (0x60 bytes), 0x3c / 0x40 the shrubs' (0x70), 0x48 / 0x4c the mobys' (0x88); each
instance block a 16-byte head (its count first), then the records, then up to 15 bytes of padding. Every record's class
is in its kind's class list (the block at 0x30 / 0x3c / 0x48: a count, then the classes).

    python3 tools/cook/rac3_gameplay.py to-json <iso> <level> <out.json>      the level's gameplay file as a document
    python3 tools/cook/rac3_gameplay.py unpack <iso> <level> <out.bin>        the level's gameplay file, unpacked
    python3 tools/cook/rac3_gameplay.py to-bin <in.json> <out.bin> [--wad]    the document back to the file (--wad: packed)
    python3 tools/cook/rac3_gameplay.py sectors <iso> <in.json> <build dir> [--larger-unpacked]   the document as the disc's
        sectors it replaces: <build>/sectors/<first sector>.bin and .orig, the stamp of the disc's sectors (rac::content's
        SectorOverlay; packed, in place: refused when it packs larger, or unpacks larger without --larger-unpacked)
    python3 tools/cook/rac3_gameplay.py rac1-to-json <rac1 assets> <level> <out.json>   rac1's level (its mobys) as a document
    python3 tools/cook/rac3_gameplay.py rac1-disc-file <rac1 assets> <in.json> <mod dir>   the document as the mod's disc files (PAL twin, data.wad)
        (<mod>/disc/levels/levelNN/gameplay_ntsc.bin, the disc's size)
    python3 tools/cook/rac3_gameplay.py check <iso> [level ...]               every level through the document and back
    python3 tools/cook/rac3_gameplay.py survey <iso>                          the instance blocks' layout on every level
    python3 tools/cook/rac3_gameplay.py list <in.json>                        the instances, one a line
"""
import base64
import json
import math
import os
import struct
import sys

SECTOR = 0x800
TOC_SECTOR = 1001          # toc_read: 16 sectors
TOC_SIZE = 0x8000
LEVEL_TABLE = 0x7400       # + 0x18 L: AUDIO, LEVEL, SCENE headers (sector, sectors)
LEVEL_SLOTS = 128
HEAD_WORDS = 40            # the file's head: 0xa0 bytes
HEAD_SIZE = HEAD_WORDS * 4

# kind -> (the head's word of its class list, of its instances, the record's size, its fields)
# a field: name -> (offset, type, count); type "i" int32, "u" uint32, "f" float32
FIELDS = {
    "moby": {  # 0x88 bytes; the names as rac1's moby placement where the place matches (rac1 formats/level_gameplay.h)
        "size": ("0x00", "u", 1),          # 0x88, the record's size
        "mission": ("0x04", "i", 1),       # -1 or 0 (Going Commando / UYA tools: the mission)
        "uid": ("0x10", "i", 1),
        "class": ("0x28", "i", 1),         # o_class: in the moby class list
        "scale": ("0x2c", "f", 1),
        "distances": ("0x30", "i", 4),     # draw / update distances (as stored)
        "position": ("0x40", "f", 3),
        "rotation": ("0x4c", "f", 3),      # Euler angles, radians
        "group": ("0x58", "i", 1),
        "rooted": ("0x5c", "i", 1),
        "rooted_distance": ("0x60", "f", 1),
        "pvar_index": ("0x68", "i", 1),
        "occlusion": ("0x6c", "i", 1),
        "mode_bits": ("0x70", "i", 1),
        "colour": ("0x74", "i", 3),
        "light": ("0x80", "i", 1),
    },
    "tie": {  # 0x60 bytes
        "class": ("0x00", "i", 1),
        "draw_distance": ("0x04", "i", 1),
        "occlusion_index": ("0x0c", "i", 1),
        "matrix": ("0x10", "f", 12),       # three rows of four (the rotation and scale)
        "position": ("0x40", "f", 3),
        "position_w": ("0x4c", "f", 1),
        "uid": ("0x54", "i", 1),
    },
    "shrub": {  # 0x70 bytes
        "class": ("0x00", "i", 1),
        "mip_distance": ("0x04", "f", 1),
        "matrix": ("0x10", "f", 12),
        "position": ("0x40", "f", 3),
        "position_w": ("0x4c", "f", 1),
        "colour": ("0x50", "i", 3),
    },
}
KINDS = {"moby": (0x48, 0x4c, 0x88), "tie": (0x30, 0x34, 0x60), "shrub": (0x3c, 0x40, 0x70)}

# rac1's gameplay file (rac1-native-game src/formats/level_gameplay.{h,cpp} at 39677a71: 36 block offsets, the moby
# instances the block of word 17, 0x78-byte records with their size first; its ties and shrubs below): the same document. The disc's file is WAD LZ packed as RAC3's.
RAC1_FIELDS = {
    "moby": {  # 0x78 bytes; the names as rac1's MobyPlacement
        "size": ("0x00", "u", 1),          # 0x78
        "spawn_flags": ("0x08", "i", 1),   # the spawn rule (level_load.cpp: 1 / 2 / 0x10 by a mission, 4 gone once destroyed)
        "uid": ("0x0c", "i", 1),
        "class": ("0x18", "i", 1),
        "scale": ("0x1c", "f", 1),
        "draw_distance": ("0x20", "f", 1),
        "update_distance": ("0x24", "i", 1),
        "position": ("0x30", "f", 3),
        "rotation": ("0x3c", "f", 3),
        "group": ("0x48", "i", 1),
        "rooted": ("0x4c", "i", 1),
        "rooted_distance": ("0x50", "f", 1),
        "pvar_index": ("0x58", "i", 1),
        "occlusion": ("0x5c", "i", 1),
        "mode_bits": ("0x60", "i", 1),
        "colour": ("0x64", "i", 3),
        "light": ("0x70", "i", 1),
    },
}
# rac1's ties and shrubs (level_load.cpp, "the tie instances" / "the shrub instances": what the load reads of each record;
# all 19 levels' blocks fit these sizes, every class in its list)
RAC1_FIELDS["tie"] = {  # 0xe0 bytes
    "class": ("0x00", "i", 1),
    "draw_distance": ("0x04", "i", 1),    # (read as an int, made a float)
    "occlusion_index": ("0x0c", "i", 1),  # (the instance's +0x18)
    "matrix": ("0x10", "f", 12),          # three rows of four (the rotation and scale)
    "position": ("0x40", "f", 3),
    "position_w": ("0x4c", "f", 1),       # (overwritten at the load by the class's value)
}                                         # +0x50..+0xcf: the static lighting (0x80 bytes), +0xd0: a halfword the load keeps
RAC1_FIELDS["shrub"] = {  # 0x70 bytes
    "class": ("0x00", "i", 1),
    "draw_distance": ("0x04", "f", 1),    # (16 at least, at the load)
    "matrix": ("0x10", "f", 12),
    "position": ("0x40", "f", 3),
    "position_w": ("0x4c", "f", 1),
    "colour": ("0x50", "i", 3),
}                                         # +0x60: a halfword the load keeps
# game -> (the head's words, kind -> (class list word's offset, instances', record size), the fields)
LAYOUTS = {
    "rac3": (HEAD_WORDS, KINDS, FIELDS),
    "rac1": (36, {"moby": (0x40, 0x44, 0x78), "tie": (0x30, 0x34, 0xe0), "shrub": (0x38, 0x3c, 0x70)}, RAC1_FIELDS),
}


RAC1_GAMEPLAY_GROWTH = 0x10000  # (rac1's composer's budget over its base level's file: level_compose.cpp build_gameplay)


def _region(doc, word):
    at = doc["header"][word]
    return next((r for r in doc["regions"] if r["at"] == at), None) if at else None


def _raw(r):
    return bytearray(base64.b64decode(r["raw"]))


def _set_raw(r, b):
    b = bytes(b) + bytes((-len(b)) % 16)  # (the next block 16-aligned, as the disc's are)
    r["raw"] = _b64(b)


def _fixup_rows(b):
    """A fixup block's rows (pvar index, offset) up to the first negative index, and the bytes from it on."""
    rows, k = [], 0
    while k + 8 <= len(b):
        i, o = struct.unpack_from("<2i", b, k)
        if i < 0:
            break
        rows.append((i, o))
        k += 8
    return rows, bytes(b[k:])


def rac1_add_moby(doc, like, position, rotation=None):
    """Add a moby to a rac1 gameplay document as rac1's composer places one (level_compose.cpp place_mobys): a copy of the
    record `like` (its index in the moby block) appended after the others (the moby links and groups name records by their
    place: appending moves none), a uid of its own (the largest + 1), no spawn rule but "gone once destroyed" kept, no
    group; its pvars copied into an entry of their own, the words naming another moby none (-1), its pvar pointers and
    shared pvar pointers given the new entry too. Returns the new record's index."""
    if doc.get("game") != "rac1":
        raise ValueError("not a rac1 gameplay source")
    mob = next(r for r in doc["regions"] if r.get("instances") == "moby")
    recs = mob["records"]
    if not 0 <= like < len(recs):
        raise ValueError(f"no moby record {like}")
    if len(recs) + 1 + mob["head"][1] > 0x7ff:
        raise ValueError("too many mobys: the game's per-moby tables hold 0x7ff")
    r = json.loads(json.dumps(recs[like]))
    r["uid"] = max(x["uid"] for x in recs) + 1
    r["position"] = [float(v) for v in position]
    if rotation is not None:
        r["rotation"] = [float(v) for v in rotation]
    f = r["spawn_flags"]
    r["spawn_flags"] = 4 if f & 4 else 0
    r["group"] = -1  # (+0x48: the composer's "its moby group", none)
    pi = r["pvar_index"]
    if pi >= 0:
        tr, dr = _region(doc, 21), _region(doc, 22)
        table, data = _raw(tr), _raw(dr)
        if pi * 8 + 8 > len(table):
            raise ValueError(f"record {like}'s pvars are not in the table")
        off, size = struct.unpack_from("<2i", table, pi * 8)
        copy = bytearray(data[off:off + size])
        lr = _region(doc, 20)
        if lr is not None:
            for i, o in _fixup_rows(_raw(lr))[0]:
                if i == pi and 0 <= o and o + 4 <= len(copy):
                    struct.pack_into("<i", copy, o, -1)
        ni = len(table) // 8
        at = len(data)
        data += copy
        table += struct.pack("<2i", at, size)
        _set_raw(tr, table)
        _set_raw(dr, data)
        pr = _region(doc, 23)
        if pr is not None:
            rows, end = _fixup_rows(_raw(pr))
            rows += [(ni, o) for i, o in rows if i == pi]
            _set_raw(pr, b"".join(struct.pack("<2i", *x) for x in rows) + end)
        sr = _region(doc, 19)
        if sr is not None:
            b = _raw(sr)
            dsize, n = struct.unpack_from("<2i", b, 0)
            rows = [struct.unpack_from("<2I", b, 0x10 + dsize + 8 * k) for k in range(n)]
            rows += [((w & 0xffff0000) | ni, o) for w, o in rows if (w & 0xffff) == pi]
            out = bytearray(b[:0x10 + dsize]) + b"".join(struct.pack("<2I", *x) for x in rows)
            struct.pack_into("<i", out, 4, len(rows))
            _set_raw(sr, out)
        r["pvar_index"] = ni
    recs.append(r)
    return len(recs) - 1


def rac1_add_static(doc, kind, like, position, matrix=None):
    """Add a tie or a shrub to a rac1 gameplay document: a copy of the record `like` (its class, draw distance, the tie's
    occlusion id and static lighting, the shrub's colour), at `position` (its matrix `like`'s unless given: three rows of
    four). The load (level_load.cpp, the tie and shrub instances) counts a class's instances from its first one on and
    takes a class seen again later as a new run, so the copy goes right after the last record of `like`'s run of its
    class. Nothing names a tie or a shrub by its place: a tie's occlusion and LOD masks (block 35) are looked up by its
    occlusion id once the count differs from the file's (the copy: its original's masks). Returns the new record's
    index."""
    if doc.get("game") != "rac1" or kind not in ("tie", "shrub"):
        raise ValueError("a rac1 gameplay source and a tie or a shrub")
    reg = next(r for r in doc["regions"] if r.get("instances") == kind)
    recs = reg["records"]
    if not 0 <= like < len(recs):
        raise ValueError(f"no {kind} record {like}")
    cls = recs[like]["class"]
    at = like
    while at + 1 < len(recs) and recs[at + 1]["class"] == cls:
        at += 1
    r = json.loads(json.dumps(recs[like]))
    r["position"] = [float(v) for v in position]
    if matrix is not None:
        r["matrix"] = [float(v) for v in matrix]
    recs.insert(at + 1, r)
    return at + 1


def rac1_remove_moby(doc, index):
    """Remove a moby from a rac1 gameplay document. The game names mobys by their place in the moby block (the uid map its
    load builds, level_load.cpp 0x1ac780, is by record; the uid itself, +0x0c, names a moby to the save's "destroyed"
    table and to the level's code): the record taken out, every word naming a moby by its place made to name the same
    moby at its new place, and the ones naming the removed moby made to name none, as the load makes them for a moby
    that does not spawn (a destroyed one): the pvar words of the moby links (block 20) -1, the entry dropped from its
    moby groups (block 18; a group left empty: none). The uids kept; the removed moby's pvars left in their table, as a
    destroyed moby's are (no moby moves them, the load passes them by). Returns the removed record."""
    if doc.get("game") != "rac1":
        raise ValueError("not a rac1 gameplay source")
    mob = next(r for r in doc["regions"] if r.get("instances") == "moby")
    recs = mob["records"]
    if not 0 <= index < len(recs):
        raise ValueError(f"no moby record {index}")

    def renamed(v):
        return v if v < index else (-1 if v == index else v - 1)

    lr, tr, dr = _region(doc, 20), _region(doc, 21), _region(doc, 22)
    if lr is not None and tr is not None and dr is not None:
        table, data = _raw(tr), _raw(dr)
        for i, o in _fixup_rows(_raw(lr))[0]:
            if i * 8 + 8 > len(table):
                continue
            at = struct.unpack_from("<i", table, i * 8)[0] + o
            if 0 <= at and at + 4 <= len(data):
                v = struct.unpack_from("<i", data, at)[0]
                if v >= 0:
                    struct.pack_into("<i", data, at, renamed(v))
        _set_raw(dr, data)
    gr = _region(doc, 18)
    if gr is not None:
        b = _raw(gr)
        n = struct.unpack_from("<i", b, 0)[0]
        base = 0x10 + 4 * n
        for g in range(n):
            off = struct.unpack_from("<i", b, 0x10 + 4 * g)[0]
            if off < 0:
                continue
            ids, k = [], base + off
            while True:
                w = struct.unpack_from("<H", b, k)[0]
                ids.append(w & 0x7fff)
                k += 2
                if w & 0x8000:
                    break
            kept = [renamed(v) for v in ids if renamed(v) >= 0]
            if not kept:
                struct.pack_into("<i", b, 0x10 + 4 * g, -1)
                continue
            for j, v in enumerate(kept):  # (in the list's own room: what follows its new end is read by no one)
                struct.pack_into("<H", b, base + off + 2 * j, v | (0x8000 if j == len(kept) - 1 else 0))
        _set_raw(gr, b)
    return recs.pop(index)


def layout(game):
    if game not in LAYOUTS:
        raise ValueError(f"no gameplay layout for {game!r}")
    return LAYOUTS[game]


# ---- the disc ----

def read_sectors(f, sector, count):
    f.seek(sector * SECTOR)
    data = f.read(count * SECTOR)
    if len(data) != count * SECTOR:
        raise ValueError(f"sector {sector}: past the image's end")
    return data


def level_gameplay_packed(iso, level):
    """The level's gameplay file as the disc has it (WAD LZ), or None when the level's slot is empty."""
    with open(iso, "rb") as f:
        toc = read_sectors(f, TOC_SECTOR, TOC_SIZE // SECTOR)
        entry = struct.unpack_from("<6I", toc, LEVEL_TABLE + 0x18 * level)
        if entry[2] == 0:
            return None
        head = struct.unpack_from("<24I", read_sectors(f, entry[2], 1))
        base, sector, count = head[1], head[8], head[9]
        if head[0] != 0x60 or head[2] != level or count == 0:
            raise ValueError(f"level {level}: not a LEVEL header of the layout known (size {head[0]:#x}, level {head[2]})")
        return read_sectors(f, base + sector, count)


def levels(iso):
    with open(iso, "rb") as f:
        toc = read_sectors(f, TOC_SECTOR, TOC_SIZE // SECTOR)
    return [lv for lv in range(LEVEL_SLOTS) if struct.unpack_from("<I", toc, LEVEL_TABLE + 0x18 * lv + 8)[0] != 0]


def gameplay_place(iso, level):
    """Where the level's gameplay file is on the disc: (first sector, sectors), from its LEVEL header's +0x20/+0x24."""
    with open(iso, "rb") as f:
        toc = read_sectors(f, TOC_SECTOR, TOC_SIZE // SECTOR)
        entry = struct.unpack_from("<6I", toc, LEVEL_TABLE + 0x18 * level)
        if entry[2] == 0:
            raise ValueError(f"level {level}: an empty slot")
        head = struct.unpack_from("<24I", read_sectors(f, entry[2], 1))
    return head[1] + head[8], head[9]


def rac1_gameplay_path(assets, level):
    """rac1's gameplay file as its setup cut it from the disc (assets/disc/levels/levelNN/gameplay_ntsc.bin, NTSC-U)."""
    return os.path.join(assets, "disc", "levels", "level%02d" % level, "gameplay_ntsc.bin")


def rac1_gameplay_packed(assets, level):
    with open(rac1_gameplay_path(assets, level), "rb") as f:
        return f.read()


def rac1_disc_file(assets, doc):
    """An edited rac1 gameplay document as a mod's disc file: (its path under disc/, its bytes). rac1 takes a mod's disc
    file only at the original's size (docs/mods.md, "Disc files"): the file packed by wad_compress, padded with zeros to
    the disc's (the stream's head says where it ends); larger packed, or larger unpacked than the disc's, refused."""
    if doc.get("game") != "rac1":
        raise ValueError("not a rac1 gameplay source")
    level = doc["level"]
    orig = rac1_gameplay_packed(assets, level)
    data = from_doc(doc)
    if len(data) > len(wad_decompress(orig)) + RAC1_GAMEPLAY_GROWTH:
        raise ValueError(f"level {level}: the edited file is more than {RAC1_GAMEPLAY_GROWTH:#x} bytes larger unpacked "
                         "than the disc's (rac1's composer's budget): not placed")
    packed = wad_compress(data)
    if len(packed) > len(orig):
        raise ValueError(f"level {level}: the edited file packs to {len(packed)} bytes, more than the disc's {len(orig)}")
    return "levels/level%02d/gameplay_ntsc.bin" % level, packed + bytes(len(orig) - len(packed))


def rac1_pal_doc(assets, doc):
    """The PAL gameplay file's document for an edited (NTSC-U) one. The disc has both files per level
    (levels/levelNN/gameplay_pal.bin, read by the game's 50 Hz mode: level_load.cpp, 0x15ed80 set); they differ only
    in the pvar data (block 22: values tuned for 50 Hz). The PAL document is the edited one with, in the pvar data,
    the PAL file's bytes wherever the edit left the NTSC file's as they were: in the original entries, and in an entry
    an edit added (a copy of an original's, rac1_add_moby) those of the original it was copied from (an entry of the
    same size whose bytes it has, the moby-link words it set to -1 aside). An edit's own bytes stay."""
    level = doc["level"]
    n0 = to_doc(wad_decompress(rac1_gameplay_packed(assets, level)), level, "rac1")
    with open(os.path.join(assets, "disc", "levels", "level%02d" % level, "gameplay_pal.bin"), "rb") as f:
        p0 = to_doc(wad_decompress(f.read()), level, "rac1")
    for w in range(len(n0["header"])):
        a, b = _region(n0, w), _region(p0, w)
        if w != 22 and (a or {}).get("raw") != (b or {}).get("raw"):
            raise ValueError(f"level {level}: the PAL file differs from the NTSC-U one outside the pvar data (block {w})")
    out = json.loads(json.dumps(doc))
    er = _region(out, 22)
    if er is None:
        return out
    e, n, p = _raw(er), _raw(_region(n0, 22)), _raw(_region(p0, 22))
    for i in range(min(len(n), len(e))):
        if e[i] == n[i]:
            e[i] = p[i]
    table, table0 = _raw(_region(doc, 21)), _raw(_region(n0, 21))
    entries0 = [struct.unpack_from("<2i", table0, 8 * k) for k in range(len(table0) // 8)]
    for k in range(len(entries0), len(table) // 8):
        off, size = struct.unpack_from("<2i", table, 8 * k)
        if off < len(n) or size <= 0:
            continue
        copy = _raw(_region(doc, 22))[off:off + size]

        def same(o0):
            src = n[o0:o0 + size]
            return len(src) == size and all(copy[i] == src[i] or copy[i:i + 4 - i % 4] == b"\xff" * (4 - i % 4)
                                            for i in range(size))
        src = next((o0 for o0, s0 in entries0 if s0 == size and same(o0)), None)
        if src is None:
            continue  # (no original it was copied from: its bytes as they are)
        for i in range(size):
            if copy[i] == n[src + i]:
                e[off + i] = p[src + i]
    _set_raw(er, e[:len(_raw(er))])
    return out


def rac1_pal_disc_file(assets, doc):
    """An edited rac1 gameplay document's PAL file as a mod's disc file (rac1_pal_doc; packed and padded to the disc's
    gameplay_pal.bin, as rac1_disc_file does the NTSC-U one)."""
    level = doc["level"]
    with open(os.path.join(assets, "disc", "levels", "level%02d" % level, "gameplay_pal.bin"), "rb") as f:
        orig = f.read()
    packed = wad_compress(from_doc(rac1_pal_doc(assets, doc)))
    if len(packed) > len(orig):
        raise ValueError(f"level {level}: the edited PAL file packs to {len(packed)} bytes, more than the disc's {len(orig)}")
    return "levels/level%02d/gameplay_pal.bin" % level, packed + bytes(len(orig) - len(packed))


def fnv1a64(b):
    """FNV-1a 64 of `b` (the stamp rac::content's SectorOverlay checks a patch's disc with)."""
    h = 0xcbf29ce484222325
    for c in b:
        h = ((h ^ c) * 0x100000001b3) & 0xffffffffffffffff
    return h


def gameplay_sectors(iso, doc, larger_unpacked=False):
    """The sectors an edited gameplay document puts on the disc: (first sector, bytes), the file packed by wad_compress and
    padded with zeros to the sectors the disc gives it (the game reads that many; the stream's head says where it ends). In
    place only: a file that packs larger than the disc's is refused (the game sizes its buffer from the LEVEL header's count,
    level_load.md section 4; a larger count is not tried yet), and so is one larger unpacked than the disc's unless
    `larger_unpacked`."""
    first, count = gameplay_place(iso, doc["level"])
    data = from_doc(doc)
    disc_size = len(wad_decompress(level_gameplay_packed(iso, doc["level"])))
    if len(data) > disc_size and not larger_unpacked:
        raise ValueError(f"level {doc['level']}: the edited file is {len(data)} bytes unpacked, more than the disc's "
                         f"{disc_size}: not placed (where the game unpacks it, a larger file is not tried yet)")
    packed = wad_compress(data)
    if len(packed) > count * SECTOR:
        raise ValueError(f"level {doc['level']}: the edited file packs to {len(packed)} bytes, more than the disc's "
                         f"{count} sectors ({count * SECTOR} bytes): not placed")
    return first, packed + bytes(count * SECTOR - len(packed))


def write_sectors(build, iso, first, data):
    """A patch of the disc's sectors for SectorOverlay: <build>/sectors/<first>.bin, and beside it <first>.orig, the FNV-1a
    64 of the sectors it replaces on the disc it was made from (another disc's are not replaced: the overlay refuses it)."""
    with open(iso, "rb") as f:
        orig = read_sectors(f, first, len(data) // SECTOR)
    out = os.path.join(build, "sectors", "%08x" % first)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out + ".bin", "wb") as f:
        f.write(data)
    with open(out + ".orig", "w") as f:
        f.write("fnv1a64 %016x\n" % fnv1a64(orig))

# ---- WAD LZ (Going Commando's stream; the decoder is rac3-native-game src/formats/wad_lz.cpp's, line for line) ----

# The WAD LZ streams: the games' decoder (RAC1 0x24d8d0, RAC3 0x800160: the same routine) reads the codes through the
# scratchpad in 0x2000-byte halves; a half ends with an end code (`12 00 00`, then padding) and the codes go on at the next
# half; no code straddles two halves; a literal code right after literals traps (the decoder's teq). The encoder and the
# strict decoder below are rac1's (rac1-native-game src/formats/wad_encode.{h,cpp} at 39677a71), ported as they are.
WAD_HALF = 0x2000
_WAD_ROOM = WAD_HALF - 3 - 3  # the end code and the decoder's three-byte look past a packet


def wad_decompress(blob):
    """The games' decoder on `blob`, step by step (its scratchpad halves included): a ValueError where the game would
    trap or read past its two halves."""
    if len(blob) < 0x10 or blob[:3] != b"WAD":
        raise ValueError("not a WAD LZ stream")
    size = struct.unpack_from("<I", blob, 3)[0]
    spr = bytearray(2 * WAD_HALF)
    st = {"madr": 0x10, "half": 0}
    out = bytearray()

    def dma():
        h, m = st["half"], st["madr"]
        spr[h:h + WAD_HALF] = bytes(WAD_HALF)
        if m < len(blob):
            k = min(WAD_HALF, len(blob) - m)
            spr[h:h + k] = blob[m:m + k]
        st["half"] = h ^ WAD_HALF

    def rd(q):
        if q < 0 or q >= 2 * WAD_HALF:
            raise ValueError("WAD LZ: a read outside the scratchpad's two halves")
        return spr[q]

    dma()
    st["madr"] += WAD_HALF
    dma()
    st["madr"] += WAD_HALF
    size -= 0x10
    pos = 0
    end = (1 << 31) if size > 0x1fff else pos + size
    state = "first"
    while True:
        if state == "first":
            lit = rd(pos) - 0x11
            if lit > 0:
                pos += 1
                for _ in range(lit):
                    out.append(rd(pos))
                    pos += 1
                state = "next"
            else:
                state = "top"
            continue
        if pos >= end:
            break
        v = rd(pos)
        pos += 1
        if state == "top" and v < 0x10:
            if v == 0:
                v = rd(pos) + 0xf
                pos += 1
            for _ in range(v + 3):
                out.append(rd(pos))
                pos += 1
            state = "next"
            continue
        copy, dist, n = True, 0, 0
        if v >= 0x40:
            dist = 1 + ((v >> 2) & 7) + rd(pos) * 8
            pos += 1
            n = (v >> 5) - 1
        elif v >= 0x20:
            n = v & 0x1f
            if n == 0:
                n = rd(pos) + 0x1f
                pos += 1
            dist = 1 + (rd(pos) >> 2) + rd(pos + 1) * 64
            pos += 2
        elif v >= 0x10:
            far = (v & 8) << 11
            n = v & 7
            if n == 0:
                n = rd(pos) + 7
                pos += 1
            d = (rd(pos) >> 2) + rd(pos + 1) * 64
            pos += 2
            if far + d == 0:
                if n != 1:  # the end of a half
                    dma()
                    size -= WAD_HALF
                    st["madr"] += WAD_HALF
                    pos = st["half"]
                    end = (1 << 31) if size > 0x1fff else pos + size
                    state = "top"
                    continue
                copy = False
            else:
                dist = far + d + 0x4000
        else:
            raise ValueError(f"WAD LZ: a literal code after literals (the game's teq) at output {len(out)}")
        if copy:
            frm = len(out) - dist
            if frm < 0:
                raise ValueError(f"WAD LZ: a match before the output's start at {len(out)}")
            for i in range(n + 2):
                out.append(out[frm + i])
        k = rd(pos - 2) & 3
        if k == 0:
            state = "top"
            continue
        for i in range(3):
            rd(pos + i)  # (the decoder reads three bytes whatever k is)
        for i in range(k):
            out.append(rd(pos + i))
        pos += k
        state = "next"
    return bytes(out)


class _WadWriter:
    def __init__(self):
        self.body, self.cur, self.state = bytearray(), bytearray(), "top"

    def close_half(self):
        self.cur += b"\x12\x00\x00"
        self.cur += bytes(WAD_HALF - len(self.cur))
        self.body += self.cur
        self.cur = bytearray()
        self.state = "top"

    def space(self):
        return _WAD_ROOM - len(self.cur)

    def packet(self, b, nxt):
        if len(b) > self.space():
            self.close_half()
        self.cur += b
        self.state = nxt

    def finish(self):
        total = 0x10 + len(self.body) + len(self.cur)
        return b"WAD" + struct.pack("<I", total) + bytes(9) + bytes(self.body) + bytes(self.cur)


def _wad_literals(w, data, i, n):
    while n > 0:
        if n < 4:  # (the no-op match carries them)
            w.packet(bytes([0x11, n, 0]) + data[i:i + n], "next")
            return
        if w.state == "next":
            w.packet(b"\x11\x00\x00", "top")
        room = w.space() - 2 if w.space() >= 2 else 0
        c = min(n, 273, room)
        if c < n and n - c < 4:
            c = n - 4 if n >= 4 else 0
        if c < 4:
            w.close_half()
            continue
        code = bytes([c - 3]) if c <= 18 else bytes([0, c - 18])
        w.packet(code + data[i:i + c], "next")
        i += c
        n -= c


def _wad_match_code(dist, length, k):
    d = dist - 1
    if 3 <= length <= 8 and d < 2048:
        return bytes([((length - 1) << 5) | ((d & 7) << 2) | k, d >> 3])
    n = length - 2
    t0, t1 = ((d & 0x3f) << 2) | k, d >> 6
    if n <= 31:
        return bytes([0x20 | n, t0, t1])
    return bytes([0x20, n - 0x1f, t0, t1])


def _wad_key(data, p):  # (rac1's 16-bit hash of three bytes: its chains, collisions included)
    return (((data[p] << 16 | data[p + 1] << 8 | data[p + 2]) * 2654435761) & 0xffffffff) >> 16


def _wad_matches(data, chain):
    n = len(data)
    head, prev = {}, [-1] * n
    out = []
    i = 0
    while i < n:
        best_len, best_dist = 0, 0
        if i + 3 <= n:
            limit = min(288, n - i)
            key = _wad_key(data, i)
            cand = head.get(key, -1)
            tries = chain
            while cand >= 0 and tries > 0 and i - cand <= 16384:
                if data[cand:cand + 3] == data[i:i + 3] and (best_len == 0 or data[cand + best_len] == data[i + best_len]):
                    L = 3
                    while L < limit and data[cand + L] == data[i + L]:
                        L += 1
                    if L > best_len:
                        best_len, best_dist = L, i - cand
                        if L == limit:
                            break
                tries -= 1
                cand = prev[cand]
            prev[i] = head.get(key, -1)
            head[key] = i
        if best_len >= 3:
            out.append((i, best_dist, best_len))
            e = i + best_len
            for q in range(i + 1, min(e, n - 2 if n >= 2 else 0)):
                k = _wad_key(data, q)
                prev[q] = head.get(k, -1)
                head[k] = q
            i = e
        else:
            i += 1
    return out


def wad_compress(data, chain=8, lz=True):
    """`data` as a WAD LZ stream the games' decoder accepts (rac1's wad_encode: greedy LZ77, hash chains of `chain`
    places, distances up to 16384, lengths 3..288; no packet across a half's end, each half closed with `12 00 00`)."""
    data = bytes(data)
    n = len(data)
    ms = _wad_matches(data, chain) if lz else []
    w = _WadWriter()
    cursor = 0
    for idx, (pos, dist, ln) in enumerate(ms):
        if pos > cursor:
            _wad_literals(w, data, cursor, pos - cursor)
        after = pos + ln
        nxt = ms[idx + 1][0] if idx + 1 < len(ms) else n
        k = nxt - after if nxt - after <= 3 else 0
        w.packet(_wad_match_code(dist, ln, k) + data[after:after + k], "next" if k else "top")
        cursor = after + k
    if n > cursor:
        _wad_literals(w, data, cursor, n - cursor)
    return w.finish()


def wad_compress_stored(data):
    """`data` as a WAD LZ stream of literal runs only (no matches: larger than the disc's)."""
    return wad_compress(data, lz=False)

# ---- the document ----

def _b64(b):
    return base64.b64encode(b).decode("ascii")


def _f32_to_json(bits):
    v = struct.unpack("<f", struct.pack("<I", bits))[0]
    if not math.isfinite(v):
        return "f:%08x" % bits
    return v  # (a double holds a float32 exactly; json writes the shortest text that reads back to it)


def _f32_from_json(v):
    if isinstance(v, str):
        return int(v[2:], 16)
    return struct.unpack("<I", struct.pack("<f", v))[0]


def decode_record(kind, rec, game="rac3"):
    words = struct.unpack("<%dI" % (len(rec) // 4), rec)
    out, used = {}, set()
    for name, (off, typ, n) in layout(game)[2][kind].items():
        o = int(off, 16) // 4
        vals = []
        for k in range(n):
            w = words[o + k]
            used.add(o + k)
            vals.append(_f32_to_json(w) if typ == "f" else (w if typ == "u" else struct.unpack("<i", struct.pack("<I", w))[0]))
        out[name] = vals[0] if n == 1 else vals
    for i, w in enumerate(words):
        if i not in used:
            out["+0x%02x" % (i * 4)] = "%08x" % w
    return out


def encode_record(kind, size, rec, game="rac3"):
    words = [0] * (size // 4)
    known = layout(game)[2][kind]
    for key, v in rec.items():
        if key.startswith("+0x"):
            words[int(key[1:], 16) // 4] = int(v, 16)
            continue
        if key not in known:
            raise ValueError(f"{kind} record: no field {key!r}")
        off, typ, n = known[key]
        vals = v if n > 1 else [v]
        if len(vals) != n:
            raise ValueError(f"{kind} record: {key} takes {n} values")
        for k, x in enumerate(vals):
            words[int(off, 16) // 4 + k] = _f32_from_json(x) if typ == "f" else (int(x) & 0xffffffff)
    return struct.pack("<%dI" % len(words), *words)


def instance_blocks(data, game="rac3"):
    """kind -> (offset, count, record size) for the kinds whose block is present."""
    words, kinds, _ = layout(game)
    head = struct.unpack_from("<%dI" % words, data)
    out = {}
    for kind, (_, inst, size) in kinds.items():
        off = head[inst // 4]
        if off:
            out[kind] = (off, struct.unpack_from("<I", data, off)[0], size)
    return out


def to_doc(data, level=None, game="rac3"):
    words = layout(game)[0]
    head_size = words * 4
    if len(data) < head_size:
        raise ValueError("a gameplay file shorter than its head")
    head = list(struct.unpack_from("<%dI" % words, data))
    starts = sorted(set(o for o in head if head_size <= o < len(data)) | {head_size})
    inst = {off: (kind, count, size) for kind, (off, count, size) in instance_blocks(data, game).items()}
    regions = []
    for k, at in enumerate(starts):
        end = starts[k + 1] if k + 1 < len(starts) else len(data)
        if at in inst:
            kind, count, size = inst[at]
            rec_end = at + 16 + count * size
            if rec_end > end:
                raise ValueError(f"the {kind} block at {at:#x}: {count} records do not fit before {end:#x}")
            regions.append({
                "at": at, "instances": kind, "head": list(struct.unpack_from("<4I", data, at)),
                "records": [decode_record(kind, data[at + 16 + i * size:at + 16 + (i + 1) * size], game) for i in range(count)],
                "pad": _b64(data[rec_end:end]),
            })
        else:
            regions.append({"at": at, "raw": _b64(data[at:end])})
    doc = {"format": "rac-gameplay-source", "game": game, "version": 1}
    if level is not None:
        doc["level"] = level
    doc.update({"size": len(data), "header": head, "regions": regions})
    return doc


def from_doc(doc):
    if doc.get("format") != "rac-gameplay-source" or doc.get("game") not in LAYOUTS or doc.get("version") != 1:
        raise ValueError("not a gameplay source (rac3 or rac1), version 1")
    game = doc["game"]
    words, kinds, _ = layout(game)
    head = list(doc["header"])
    out = bytearray(words * 4)
    moved = {}
    for r in doc["regions"]:
        at = len(out)
        moved[r["at"]] = at
        if "raw" in r:
            out += base64.b64decode(r["raw"])
            continue
        kind = r["instances"]
        size = kinds[kind][2]
        h = list(r["head"])
        h[0] = len(r["records"])  # (the count: an added or removed record changes it)
        out += struct.pack("<4I", *h)
        for rec in r["records"]:
            out += encode_record(kind, size, rec, game)
        pad = base64.b64decode(r["pad"])
        if len(r["records"]) != r["head"][0]:  # the records moved: the next block 16-aligned again, as the disc's are
            pad = bytes((-len(out)) % 16)
        out += pad
    for i, w in enumerate(head):
        if w in moved:
            head[i] = moved[w]
    struct.pack_into("<%dI" % words, out, 0, *head)
    return bytes(out)


def instances(doc):
    for r in doc["regions"]:
        if "records" in r:
            for i, rec in enumerate(r["records"]):
                yield r["instances"], i, rec


# ---- the commands ----

def survey(iso):
    """Every level: each instance block's records fit it, each record's class is in its kind's list, its position finite."""
    bad = 0
    for lv in levels(iso):
        data = wad_decompress(level_gameplay_packed(iso, lv))
        head = struct.unpack_from("<%dI" % HEAD_WORDS, data)
        starts = sorted(set(o for o in head if HEAD_SIZE <= o < len(data)))
        words = []
        for kind, (off, count, size) in instance_blocks(data).items():
            end = min([o for o in starts if o > off] + [len(data)])
            lst = head[KINDS[kind][0] // 4]
            classes = set(struct.unpack_from("<%dI" % struct.unpack_from("<I", data, lst)[0], data, lst + 4)) if lst else set()
            fits = off + 16 + count * size <= end < off + 16 + count * size + 16
            cls_off = int(FIELDS[kind]["class"][0], 16)
            missing = sum(1 for i in range(count)
                          if struct.unpack_from("<I", data, off + 16 + i * size + cls_off)[0] not in classes)
            odd = sum(1 for i in range(count)
                      if not all(math.isfinite(v) and abs(v) < 1e5 for v in struct.unpack_from("<3f", data, off + 16 + i * size + 0x40)))
            ok = fits and missing == 0 and odd == 0
            bad += 0 if ok else 1
            words.append(f"{kind} {count}" + ("" if ok else f" (fits {fits}, classes not listed {missing}, positions odd {odd})"))
        print(f"level {lv:2}: " + ", ".join(words))
    print("survey: " + ("every block as described" if bad == 0 else f"{bad} blocks not as described"))
    return 0 if bad == 0 else 1


def check(iso, which):
    bad = 0
    for lv in which or levels(iso):
        packed = level_gameplay_packed(iso, lv)
        data = wad_decompress(packed)
        text = json.dumps(to_doc(data, lv))
        back = from_doc(json.loads(text))
        stored = wad_decompress(wad_compress_stored(back))
        packed_ours = wad_compress(back)
        fits = len(packed_ours) <= len(packed)
        ok = back == data and stored == data and wad_decompress(packed_ours) == data and fits
        bad += 0 if ok else 1
        n = sum(1 for _ in instances(json.loads(text)))
        print(f"level {lv:2}: {len(data)} bytes, {n} instances, packed {len(packed_ours)} of the disc's {len(packed)}: " +
              ("byte-identical (document and back; packed both ways and unpacked)" if ok else
               "DIFFERS" if fits else "packs LARGER than the disc's"))
    print("check: " + ("every level byte-identical" if bad == 0 else f"{bad} levels differ"))
    return 0 if bad == 0 else 1


def main(argv):
    cmd = argv[1] if len(argv) > 1 else ""
    if cmd == "to-json" and len(argv) == 5:
        data = wad_decompress(level_gameplay_packed(argv[2], int(argv[3])))
        with open(argv[4], "w") as f:
            json.dump(to_doc(data, int(argv[3])), f, indent=1)
            f.write("\n")
        return 0
    if cmd == "unpack" and len(argv) == 5:
        with open(argv[4], "wb") as f:
            f.write(wad_decompress(level_gameplay_packed(argv[2], int(argv[3]))))
        return 0
    if cmd == "to-bin" and len(argv) in (4, 5):
        with open(argv[2]) as f:
            data = from_doc(json.load(f))
        with open(argv[3], "wb") as f:
            f.write(wad_compress(data) if argv[4:] == ["--wad"] else data)
        return 0
    if cmd == "sectors" and len(argv) in (5, 6):
        with open(argv[3]) as f:
            first, data = gameplay_sectors(argv[2], json.load(f), argv[5:] == ["--larger-unpacked"])
        write_sectors(argv[4], argv[2], first, data)
        print(f"sectors/{first:08x}.bin: {len(data) // SECTOR} sectors")
        return 0
    if cmd == "rac1-to-json" and len(argv) == 5:
        data = wad_decompress(rac1_gameplay_packed(argv[2], int(argv[3])))
        with open(argv[4], "w") as f:
            json.dump(to_doc(data, int(argv[3]), "rac1"), f, indent=1)
            f.write("\n")
        return 0
    if cmd == "rac1-disc-file" and len(argv) == 5:
        with open(argv[3]) as f:
            doc = json.load(f)
        import rac1_collision  # (the PAL twin, and data.wad when a tie's collision moves)
        for rel, data in rac1_collision.rac1_mod_files(argv[2], doc).items():
            out = os.path.join(argv[4], "disc", rel)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as f:
                f.write(data)
            print(f"disc/{rel}: {len(data)} bytes, the disc's size")
        return 0
    if cmd == "check" and len(argv) >= 3:
        return check(argv[2], [int(a) for a in argv[3:]])
    if cmd == "survey" and len(argv) == 3:
        return survey(argv[2])
    if cmd == "list" and len(argv) == 3:
        with open(argv[2]) as f:
            doc = json.load(f)
        for kind, i, rec in instances(doc):
            p = rec["position"]
            print(f"{kind:5} {i:5} class {rec['class']:5}  ({p[0]:.2f}, {p[1]:.2f}, {p[2]:.2f})")
        return 0
    print(__doc__.strip().split("\n\n")[-1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
