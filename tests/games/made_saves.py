#!/usr/bin/env python3
"""tests/games/made_saves.py <new folder> <rac1|rac2> <region> [slot:item[,item..] ..] : a save folder made up for a test of the later
games' rewards (docs/other-games.md section 5): five saves that own nothing, but the items named in the slots given. No game data in it:
only the block of the items owned, which is all the later games read. The earlier game itself cannot load these.
  made_saves.py /tmp/card rac1 us 0:0x0a,0x12     the Bomb Glove and the Walloper in slot 0
RAC1: Bomb Glove 0x0a, Visibomb Gun 0x0d, Walloper 0x12, Tesla Claw 0x13, Decoy Glove 0x19, Hologuise 0x1f
RAC2: Plasma Coil 0x1c, Lava Gun 0x1d, Bouncer 0x25, Miniturret Glove 0x29, Shield Charger 0x2d"""
import os
import struct
import sys

GAMES = {"rac1": (59912, 0x1530, 0xAA4, 0x1B0, {"us": "BASCUS-97199RATCHET", "eu": "BESCES-50916RATCHET", "jp": "BISCPS-15037RATCHET"}),
         "rac2": (99264, 0x1CF8, 0xCD0, 0x288, {"us": "BASCUS-97268RATCHET", "eu": "BESCES-51607RATCHET", "jp": "BISCPS-15056RATCHET", "kr": "BASCKA-20011RATCHET"})}


def checksum(data):
    c = 0xEDB88320
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1F45 if c & 0x8000 else c << 1) & 0xFFFFFFFF
    return c & 0xFFFF


def save(game, items):
    size, block, level, at, _ = GAMES[game]
    owned = bytearray(0x40)
    for i in items:
        owned[i] = 1
    # (the owned items where a real save has them; before and after, a record of zeros with an id no game has, to the block's usual length)
    before = at - 0x10 - 8
    records = struct.pack("<II", 0x7FFE, before) + bytes(before) + struct.pack("<II", 10, len(owned)) + owned
    after = block - 8 - len(records) - 16
    records += struct.pack("<II", 0x7FFF, after) + bytes(after) + struct.pack("<iI", -1, 0)
    out = struct.pack("<IIII", block, level, len(records), checksum(records)) + records
    return out + bytes(size - len(out))


def main():
    if len(sys.argv) < 4 or sys.argv[2] not in GAMES or sys.argv[3] not in GAMES[sys.argv[2]][4]:
        sys.exit(__doc__)
    top, game, region = sys.argv[1:4]
    slots = {}
    for a in sys.argv[4:]:
        n, items = a.split(":")
        slots[int(n)] = [int(i, 0) for i in items.split(",")]
    folder = os.path.join(top, GAMES[game][4][region])
    os.makedirs(folder)  # (an existing one is never written over: it may be a player's)
    for n in range(5):
        with open(os.path.join(folder, f"save{n}.bin"), "wb") as f:
            f.write(save(game, slots.get(n, [])))
    print(folder)


main()
