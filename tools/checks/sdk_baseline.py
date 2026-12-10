#!/usr/bin/env python3
"""tools/checks/sdk_baseline.py - a game's SDK profile keeps its baseline (docs/modding.md, section 3 and appendix A).

    python3 tools/checks/sdk_baseline.py [engine root]      (exit 0: every profile keeps its baseline; 1: what is missing)

For each sdk/profiles/<game>_mod.baseline (one entry a line: "api <name>" or "mod <name>", in table order), the header
sdk/profiles/<game>_mod.h must hold the same function-pointer entries at the same positions of its api and mod tables (both
append-only: entries after the baseline's are allowed, none before them may move or go), and the same data members before
the first entry. Read only; Python 3 alone.
"""
import os
import re
import sys

ROOT = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", ".."))
PROFILES = os.path.join(ROOT, "sdk", "profiles")


def tables(header):
    text = open(header, encoding="utf-8").read()
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    out = {}
    for m in re.finditer(r"typedef\s+struct\s+(\w+)\s*\{(.*?)\}\s*(\w+)\s*;", text, flags=re.S):
        body = m.group(2)
        entries = []
        seen_fn = False
        for decl in body.split(";"):
            decl = " ".join(decl.split())
            if not decl:
                continue
            f = re.search(r"\(\s*\*\s*(\w+)\s*\)", decl)
            if f:
                entries.append(f.group(1))
                seen_fn = True
            elif not seen_fn:
                entries.append("data:" + decl.split()[-1].lstrip("*"))
        out[m.group(3)] = entries
    return out


def main():
    bad = 0
    found = False
    for name in sorted(os.listdir(PROFILES)) if os.path.isdir(PROFILES) else []:
        if not name.endswith("_mod.baseline"):
            continue
        found = True
        game = name[: -len("_mod.baseline")]
        header = os.path.join(PROFILES, game + "_mod.h")
        t = tables(header)
        want = {"api": [], "mod": []}
        for line in open(os.path.join(PROFILES, name), encoding="utf-8"):
            line = line.split("#", 1)[0].strip()
            if line:
                kind, entry = line.split()
                want[kind].append(entry)
        for kind, struct in (("api", game + "_api"), ("mod", game + "_mod")):
            have = t.get(struct, [])
            for i, entry in enumerate(want[kind]):
                if i >= len(have) or have[i] != entry:
                    print(f"{header}: {struct}[{i}] is {have[i] if i < len(have) else 'missing'}, the baseline's {entry}")
                    bad += 1
        print(f"{game}: {len(want['api'])} api and {len(want['mod'])} mod entries of the baseline checked")
    if not found:
        print("sdk_baseline: no profile")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
