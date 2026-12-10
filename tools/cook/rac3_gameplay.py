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

def wad_decompress(b):
    if len(b) < 16 or b[:3] != b"WAD":
        raise ValueError("not a WAD LZ stream")
    total = struct.unpack_from("<I", b, 3)[0]
    if total < 16 or total > len(b):
        raise ValueError("a WAD LZ stream's size is wrong")
    s, p, out = b[16:total], 0, bytearray()
    end = len(s)

    def lit(k):
        nonlocal p
        if end - p < k:
            raise ValueError("WAD LZ: a literal past the end")
        out.extend(s[p:p + k])
        p += k

    while p < end:
        flag = s[p]
        p += 1
        if flag < 0x10:
            k = flag + 3
            if flag == 0:
                k = s[p] + 18
                p += 1
            lit(k)
            continue
        if flag < 0x20:
            ml = flag & 7
            if ml == 0:
                ml = s[p] + 7
                p += 1
            b0, b1 = s[p], s[p + 1]
            p += 2
            a, far = (flag >> 3) & 1, b1 * 0x40 + (b0 >> 2)
            if a == 0 and far == 0:
                if ml != 1:  # a pad packet: on to the next 0x1000 boundary
                    p = (p + 0xfff) & ~0xfff
                    continue
                lit(b0 & 3)
                continue
            disp, ln, little = 0x4000 * (a + 1) + far, ml + 2, b0
        elif flag < 0x40:
            ml = flag & 0x1f
            if ml == 0:
                ml = s[p] + 0x1f
                p += 1
            b1, b2 = s[p], s[p + 1]
            p += 2
            ln, disp, little = ml + 2, b2 * 0x40 + (b1 >> 2) + 1, b1
        else:
            b1 = s[p]
            p += 1
            ln, disp, little = (flag >> 5) + 1, b1 * 8 + ((flag >> 2) & 7) + 1, flag
        if disp == 0 or disp > len(out):
            raise ValueError("WAD LZ: a copy from before the start")
        src = len(out) - disp
        if disp >= ln:
            out += out[src:src + ln]
        else:
            for i in range(ln):  # (overlapping: a run)
                out.append(out[src + i])
        lit(little & 3)
    return bytes(out)


def wad_compress_stored(data):
    """A WAD LZ stream that stores `data` as literal packets only (no matches: larger than the disc's, but any decoder of
    the format reads it). No packet crosses a 0x1000 boundary of the packets (the decoder's pad packet jumps to one, so
    the boundaries are the stream's blocks; the disc's streams end blocks with pad packets too): a block's last bytes
    are a pad packet when no literal fits them."""
    body = bytearray()
    p = 0

    def fits(room, size):  # what is left of the block after a packet of `size`: none, or room for a pad packet
        r = room - size
        return r == 0 or r >= 3

    while p < len(data):
        room = 0x1000 - len(body) % 0x1000
        left = len(data) - p
        done = False
        for head, lo, hi in ((2, 18, 273), (1, 4, 18), (3, 1, 3)):  # 18..273 literals; 4..18 (flag 1..15); 1..3 (flag 0x11)
            k = min(left, hi, room - head)
            while k >= lo and not fits(room, head + k):
                k -= 1
            if k >= max(lo, 1):
                body += bytes([0, k - 18]) if head == 2 else bytes([k - 3]) if head == 1 else bytes([0x11, k, 0])
                body += data[p:p + k]
                p += k
                done = True
                break
        if not done:  # a pad packet (flag 0x12: ml 2, no distance): the decoder goes on at the next block
            body += bytes([0x12, 0, 0]) + bytes(room - 3)
    total = 16 + len(body)
    return b"WAD" + struct.pack("<I", total) + bytes(9) + bytes(body)



def _wad_match_packet(ln, disp, little):
    """One match packet of the decoder above (`little`: 0..3 literals it carries after the copy, the caller appends them)."""
    if 3 <= ln <= 8 and disp <= 0x800:  # flag 0x40..0xff: length 3..8, distance 1..0x800
        d = disp - 1
        return bytes([((ln - 1) << 5) | ((d & 7) << 2) | little, d >> 3])
    if disp <= 0x4000:  # flag 0x20..0x3f: distance 1..0x4000
        d, ml = disp - 1, ln - 2
        head = bytes([0x20 | ml]) if ml <= 0x1f else bytes([0x20, ml - 0x1f])
        return head + bytes([((d & 0x3f) << 2) | little, d >> 6])
    a, far, ml = (disp - 0x4000) >> 14, (disp - 0x4000) & 0x3fff, ln - 2  # flag 0x10..0x1f: distance 0x4000..0xbfff
    head = bytes([0x10 | (a << 3) | ml]) if 1 <= ml <= 7 else bytes([0x10 | (a << 3), ml - 7])
    return head + bytes([((far & 0x3f) << 2) | little, far >> 6])


def wad_compress(data, chain=48):
    """A WAD LZ stream of `data` with matches (greedy, hash chains of `chain` places): the decoder above's packets, none
    across a 0x1000 boundary of the packets, a block ended by a pad packet when the next packet does not fit."""
    n = len(data)
    packets = []  # (bytes) each a whole packet, a match's trailing literals included
    heads = {}
    lits = bytearray()

    def flush_literals():
        nonlocal lits
        if not lits:
            return
        if packets and packets[-1][1] and len(lits) <= 3:  # (carried by the match before: its low bits)
            pk = bytearray(packets[-1][0])
            pk[packets[-1][2]] |= len(lits)
            packets[-1] = (bytes(pk) + bytes(lits), False, 0)
            lits = bytearray()
            return
        while lits:
            k = min(len(lits), 273)
            if 1 <= k <= 3:
                packets.append((bytes([0x11, k, 0]) + bytes(lits[:k]), False, 0))
            elif k <= 18:
                packets.append((bytes([k - 3]) + bytes(lits[:k]), False, 0))
            else:
                packets.append((bytes([0, k - 18]) + bytes(lits[:k]), False, 0))
            lits = lits[k:]

    def insert(j):
        if j + 3 <= n:
            heads.setdefault(data[j:j + 3], []).append(j)

    i = 0
    while i < n:
        best, bd = 0, 0
        if i + 3 <= n:
            cands = heads.get(data[i:i + 3])
            if cands:
                lim = min(n - i, 264)
                for j in reversed(cands[-chain:]):
                    d = i - j
                    if d > 0xbfff:
                        break
                    k = 3
                    while k < lim and data[j + k] == data[i + k]:
                        k += 1
                    if k > best:
                        best, bd = k, d
                        if k == lim:
                            break
        if best >= 3:
            flush_literals()
            pk = _wad_match_packet(best, bd, 0)
            little_at = 0 if (pk[0] >= 0x40) else len(pk) - 2
            packets.append((pk, True, little_at))
            for j in range(i, i + best):
                insert(j)
            i += best
        else:
            lits.append(data[i])
            insert(i)
            i += 1
    if packets and packets[-1][1]:
        packets[-1] = (packets[-1][0], False, 0)  # (nothing after it to carry)
    flush_literals()
    body = bytearray()
    for pk, _, _ in packets:
        room = 0x1000 - len(body) % 0x1000
        left = room - len(pk)
        if left < 0 or 0 < left < 3:
            body += bytes([0x12, 0, 0]) + bytes(room - 3)
        body += pk
    total = 16 + len(body)
    return b"WAD" + struct.pack("<I", total) + bytes(9) + bytes(body)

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


def decode_record(kind, rec):
    words = struct.unpack("<%dI" % (len(rec) // 4), rec)
    out, used = {}, set()
    for name, (off, typ, n) in FIELDS[kind].items():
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


def encode_record(kind, size, rec):
    words = [0] * (size // 4)
    known = FIELDS[kind]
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


def instance_blocks(data):
    """kind -> (offset, count, record size) for the kinds whose block is present."""
    head = struct.unpack_from("<%dI" % HEAD_WORDS, data)
    out = {}
    for kind, (_, inst, size) in KINDS.items():
        off = head[inst // 4]
        if off:
            out[kind] = (off, struct.unpack_from("<I", data, off)[0], size)
    return out


def to_doc(data, level=None):
    if len(data) < HEAD_SIZE:
        raise ValueError("a gameplay file shorter than its head")
    head = list(struct.unpack_from("<%dI" % HEAD_WORDS, data))
    starts = sorted(set(o for o in head if HEAD_SIZE <= o < len(data)) | {HEAD_SIZE})
    inst = {off: (kind, count, size) for kind, (off, count, size) in instance_blocks(data).items()}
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
                "records": [decode_record(kind, data[at + 16 + i * size:at + 16 + (i + 1) * size]) for i in range(count)],
                "pad": _b64(data[rec_end:end]),
            })
        else:
            regions.append({"at": at, "raw": _b64(data[at:end])})
    doc = {"format": "rac-gameplay-source", "game": "rac3", "version": 1}
    if level is not None:
        doc["level"] = level
    doc.update({"size": len(data), "header": head, "regions": regions})
    return doc


def from_doc(doc):
    if doc.get("format") != "rac-gameplay-source" or doc.get("game") != "rac3" or doc.get("version") != 1:
        raise ValueError("not a rac3 gameplay source, version 1")
    head = list(doc["header"])
    out = bytearray(HEAD_SIZE)
    moved = {}
    for r in doc["regions"]:
        at = len(out)
        moved[r["at"]] = at
        if "raw" in r:
            out += base64.b64decode(r["raw"])
            continue
        kind = r["instances"]
        size = KINDS[kind][2]
        h = list(r["head"])
        h[0] = len(r["records"])  # (the count: an added or removed record changes it)
        out += struct.pack("<4I", *h)
        for rec in r["records"]:
            out += encode_record(kind, size, rec)
        pad = base64.b64decode(r["pad"])
        if len(r["records"]) != r["head"][0]:  # the records moved: the next block 16-aligned again, as the disc's are
            pad = bytes((-len(out)) % 16)
        out += pad
    for i, w in enumerate(head):
        if w in moved:
            head[i] = moved[w]
    struct.pack_into("<%dI" % HEAD_WORDS, out, 0, *head)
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
