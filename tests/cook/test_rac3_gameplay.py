#!/usr/bin/env python3
"""tests/cook: tools/cook/rac3_gameplay.py (docs/modding.md, section 8, RAC3's level source).

    python3 tests/cook/test_rac3_gameplay.py [<RAC3 NTSC-U iso> [level ...]]

Without a disc: a gameplay file made here (a head, a block, a moby block, a block after it) through the document and back,
an edit, a record removed and added back, the head's offsets moved; the stored WAD LZ stream on 300 random inputs. With
the player's disc (read only, nothing written from it): `survey` and `check` on its levels (all, or the ones named).
"""
import json
import os
import random
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "cook"))
import rac3_gameplay as g  # noqa: E402

fails = 0


def check(ok, what):
    global fails
    if not ok:
        print("FAIL:", what)
        fails += 1


def small_file():
    """A head of 40 words; at 0xa0 a raw block; the moby class list (head 0x48) and three mobys (head 0x4c); a raw
    block after them whose offset the head names (0x50)."""
    raw1 = bytes(range(32))
    classes = struct.pack("<4I", 3, 7, 9, 11)
    recs = b""
    for i, c in enumerate((7, 9, 11)):
        w = [0] * 34
        w[0] = 0x88
        w[0x10 // 4] = i
        w[0x28 // 4] = c
        r = bytearray(struct.pack("<34I", *w))
        struct.pack_into("<3f", r, 0x40, 1.5 * i, -2.25, 100.0 + i)
        struct.pack_into("<I", r, 0x84, 0xffffffff)
        recs += bytes(r)
    moby = struct.pack("<4I", 3, 0x190, 0, 0) + recs
    moby += bytes((-len(moby)) % 16)
    after = b"AFTER-BLOCK" + bytes(5)
    head = [0] * 40
    at = 0xa0
    head[0x8c // 4] = at
    at += len(raw1)
    head[0x48 // 4] = at
    at += len(classes)
    head[0x4c // 4] = at
    at += len(moby)
    head[0x50 // 4] = at
    return struct.pack("<40I", *head) + raw1 + classes + moby + after


def main(argv):
    data = small_file()
    doc = g.to_doc(data)
    text = json.dumps(doc)
    check(g.from_doc(json.loads(text)) == data, "the small file through the document and back")
    mobys = [r for r in doc["regions"] if r.get("instances") == "moby"]
    check(len(mobys) == 1 and len(mobys[0]["records"]) == 3, "three mobys found")
    rec = mobys[0]["records"][1]
    check(rec["class"] == 9 and rec["position"] == [1.5, -2.25, 101.0] and rec["+0x84"] == "ffffffff", "a record's fields")
    rec["position"][2] = 200.0
    edited = g.from_doc(doc)
    diff = [i for i in range(len(data)) if data[i] != edited[i]]
    check(len(edited) == len(data) and diff and min(diff) >= 0xa0 + 32 + 16 + 16 + 0x88 + 0x48 and max(diff) < 0xa0 + 32 + 16 + 16 + 0x88 + 0x4c,
          "an edited z changes its 4 bytes only")
    rec["position"][2] = 101.0
    removed = mobys[0]["records"].pop(2)
    shorter = g.from_doc(doc)
    head = struct.unpack_from("<40I", shorter)
    check(head[0x50 // 4] == struct.unpack_from("<40I", data)[0x50 // 4] - 0x90, "the block after moved back by the record (0x88, 16-aligned)")
    check(struct.unpack_from("<I", shorter, head[0x4c // 4])[0] == 2, "the count follows the records")
    check(shorter[head[0x50 // 4]:].startswith(b"AFTER-BLOCK"), "the block after is where the head says")
    mobys[0]["records"].append(removed)
    check(g.from_doc(doc) == data, "the record put back gives the file back")
    try:
        mobys[0]["records"][0]["colour_of_the_sky"] = 1
        g.from_doc(doc)
        check(False, "an unknown field is refused")
    except ValueError:
        pass
    del mobys[0]["records"][0]["colour_of_the_sky"]
    rnd = random.Random(3)
    for n in [0, 1, 2, 3, 4, 17, 18, 19, 273, 274, 4093, 4094, 4095, 4096, 4097, 70000] + [rnd.randrange(1, 20000) for _ in range(300)]:
        d = bytes(rnd.randrange(256) for _ in range(n))
        check(g.wad_decompress(g.wad_compress_stored(d)) == d, f"stored WAD LZ of {n} bytes")
        # (matches: few symbols, runs, far copies past 0x4000 and 0x8000, long ones)
        a = max(1, rnd.randrange(1, 8))
        m = bytes(rnd.randrange(a) for _ in range(n // 2)) + bytes([7]) * (n // 7) + d[: n // 3] + d[: n // 5]
        check(g.wad_decompress(g.wad_compress(m)) == m, f"WAD LZ with matches of {len(m)} bytes")
    if len(argv) > 1:
        iso = argv[1]
        check(g.survey(iso) == 0, "survey on the disc")
        check(g.check(iso, [int(a) for a in argv[2:]]) == 0, "every level through the document and back")
    print("all checks passed" if fails == 0 else f"{fails} checks failed")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
