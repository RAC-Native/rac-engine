#!/usr/bin/env python3
"""tools/checks/game_names.py - no game names in the engine's logic (docs/DESIGN.md section 3, "Rules for game differences").

    python3 tools/checks/game_names.py [engine root]     (exit 0: none; 1: each hit printed as file:line: text)

Every difference between the games goes through the game's description (a knob, a table, a hook), so the engine's code
names no game: no rac1 / RAC2_ / Rac3 / R1BT-style word, and no `RAC_GAME_ID ==` test. Comments are left out first (the
provenance lines name the games on purpose: "From src/... of rac1-native-game ..."), and so is the description's own
CMake side, which checks the games' values (cmake/RacEngine.cmake). The shared file formats' own names, R1BT, R1BD and
R1BGUARD, are let through where those files are written and read (FORMATS_IN), and nowhere else. A ps2 group's forms,
src/rac/ps2/forms/<group>/<form>/, are left out too: each is one game's code taken whole (docs/a5.md, "Groups"), game-named
by design (its include guards, its env variables and messages the game's users already know); the engine's shared code that
chooses between them names no game. src/rac/games/ is left out as well: it finds the other games on the player's computer, so
their names are its data (docs/other-games.md), and no other module may hold a list of them. Read only; needs nothing but Python 3.
"""
import os
import re
import sys

ROOT = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", ".."))
SCAN = ("src", "cmake", "CMakeLists.txt", os.path.join("tools", "behav_trace"), os.path.join("tools", "bridge"))
ALLOWED = {os.path.join("cmake", "RacEngine.cmake")}  # (the description's checks name the games' values)
NAME = re.compile(r"\b(?:rac|RAC|Rac)[0-9]|\bR[0-9]B[A-Z]|RAC_GAME_ID\s*[=!<>]")
# The names of the verification's file formats: the behaviour trace, its digest and the bridge guard's census start with these
# words in every game's files (the goldens hold them), so here they name a format, not a game. Exactly these words, and
# only in the module and the tools that write and read those files.
FORMATS = re.compile(r"\b(?:R1BT|R1BD|R1BGUARD)\b")
FORMS = os.path.join("src", "rac", "ps2", "forms", "")  # (its <group>/<form>/ directories: one game's code each)
GAMES = os.path.join("src", "rac", "games", "")  # (the list of the games: their names, folders and discs)
FORMATS_IN = tuple(os.path.join(*d, "") for d in (("src", "rac", "verify"), ("tools", "behav_trace"), ("tools", "bridge")))


def strip_c(text):
    """C / C++ / assembler: // and /* */ comments removed, string and character literals kept, lines kept."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("\n" * text.count("\n", i, j))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def strip_hash(text):
    """CMake, Python, shell: # comments removed (a # inside a quoted string kept)."""
    lines = []
    for line in text.split("\n"):
        q, cut = None, len(line)
        for k, c in enumerate(line):
            if q:
                q = None if c == q else q
            elif c in "\"'":
                q = c
            elif c == "#":
                cut = k
                break
        lines.append(line[:cut])
    return "\n".join(lines)


def files():
    for s in SCAN:
        p = os.path.join(ROOT, s)
        if os.path.isfile(p):
            yield s
        for d, _, fs in os.walk(p):
            for f in sorted(fs):
                yield os.path.relpath(os.path.join(d, f), ROOT)


hits = 0
for rel in files():
    if rel in ALLOWED or (rel.startswith(FORMS) and rel[len(FORMS):].count(os.sep) >= 2) or rel.startswith(GAMES):
        continue
    text = open(os.path.join(ROOT, rel), encoding="utf-8", errors="replace").read()
    if rel.endswith((".h", ".hpp", ".cpp", ".cc", ".c", ".S", ".in", ".def")):
        code = strip_c(text)
    elif rel.endswith((".cmake", ".txt", ".py", ".sh")):
        code = strip_hash(text)
    else:
        continue
    for no, line in enumerate(code.split("\n"), 1):
        if NAME.search(FORMATS.sub("", line) if rel.startswith(FORMATS_IN) else line):
            print(f"{rel}:{no}: {line.strip()}")
            hits += 1
print(f"game_names: {hits} hit(s) in the engine's code" if hits else "game_names: none in the engine's code")
sys.exit(1 if hits else 0)
