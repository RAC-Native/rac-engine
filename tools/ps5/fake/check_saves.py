#!/usr/bin/env python3
"""The saves of the games, on the fake PS5 (README.md): a new game saved, the game ended, started again, the save loaded.

check_saves.py <id> <program> <app folder> <disc image> <work folder>      id: rac1, rac2 or rac3 (the NTSC-U discs)

Fails when a run does not end by asking for the launcher, when the second run does not find the card's files or does not load the save,
or when the game asks for something an app is refused that it did not ask for before (KNOWN).
"""
import pathlib, shutil, sys

import run as fake


def keys(*steps):
    """RAC2's and RAC3's script: (frame, button), each held for five frames"""
    return ",".join(f"{at}:{b},{at + 5}:-" for at, b in steps)


GAMES = {
    "rac1": dict(
        env=["RAC1_DEBUG_TOOLS=1", "RAC1_BOOT=1", "RAC1_NO_MOVIES=1", "RAC1_TITLE_WAIT=5", "RAC1_FRAMES=1000"],
        save=["RAC1_SIM_INPUT=title:x..lx..x..x..x..x"], load=["RAC1_SIM_INPUT=title:dx...x..x..x"],
        saved="BASCUS-97199RATCHET/save0.bin", loaded="settings loaded with save 0",
        known=[]),
    "rac2": dict(
        env=[], pad=(2300, 2100),
        save=["RAC2_PAD_SCRIPT=" + keys((300, "start"), (500, "start"), (700, "start"), (1000, "cross"), (1140, "left"), (1200, "cross"), (1600, "cross"))],
        load=["RAC2_PAD_SCRIPT=" + keys((300, "start"), (500, "start"), (700, "start"), (900, "down"), (1000, "cross"), (1300, "cross"))],
        saved="BASCUS-97268RATCHET/save0.bin", loaded="[movie] sector 438024",  # (the opening, which the loaded game plays)
        # the folders of a clone, looked for and done without
        known=["refused fopen assets/data-discs.txt", "refused opendir assets/iso", "refused stat saves/mc0/BASCUS-97268RATCHET"]),
    "rac3": dict(
        env=["RAC3_FRAMES=2300"],  # (the scripted pad is the game's own, under the HD menus: circle is its Yes)
        save=["RAC3_PAD_SCRIPT=" + keys((1350, "start"), (1500, "down"), (1580, "cross"), (1700, "circle"), (1950, "cross"))],
        load=["RAC3_PAD_SCRIPT=" + keys((1350, "start"), (1580, "cross"), (1760, "cross"))],
        saved="BASCUS-97353RATCHET/save0.bin", loaded="[mrpw] level ",
        known=["refused mmap"]),  # (mrp.pack, 567 MB: read in pieces then)
}


def main(id, program, app, iso, work):
    g = GAMES[id]
    work = pathlib.Path(work)
    shutil.rmtree(work / "app0" / "data" / id, ignore_errors=True)
    bad = []
    for n, what in enumerate(("save", "load")):
        pad = f"{g['pad'][n]}:touch+options" if "pad" in g else ""  # (held a second: the way out of a game)
        r = fake.run(program, app, id, iso, work, 170, pad, g["env"] + g[what])
        print(f"{id}, {what}:", end=" ")
        fake.show(r)
        log = r["log"].read_text(errors="replace")
        if not r["next"].endswith("--status=0"):
            bad.append(f"{what}: the game did not go back to the launcher")
        bad += [f"{what}: {l}" for l in r["report"] if l.startswith("refused") and not l.startswith(tuple(g["known"]))]
        card = work / "app0" / "data" / id / "memcard"
        if what == "save" and not (card / g["saved"]).is_file():
            bad.append("no save on the card")
        if what == "load":
            bad += [f"load: \"{w}\" is not in the log" for w in ("files and folders read from", g["loaded"]) if w not in log]
    print(id + ":", "passed" if not bad else "FAILED\n  " + "\n  ".join(bad))
    return 1 if bad else 0


if __name__ == "__main__":
    if len(sys.argv) != 6 or sys.argv[1] not in GAMES:
        sys.exit(__doc__)
    sys.exit(main(*sys.argv[1:]))
