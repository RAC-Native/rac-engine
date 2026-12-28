#!/usr/bin/env python3
"""tools/cook/level_source.py - a level's source as structured data, and back (docs/modding.md, section 7, step M4).

    python3 tools/cook/level_source.py to-json  <level.txt>  [out.json]   (default: stdout)
    python3 tools/cook/level_source.py to-text  <level.json> [out.txt]
    python3 tools/cook/level_source.py check    <level.txt>...            (each round trip byte-identical; exit 1 if not)

The structured form is what the editor reads and writes: the level's lines as a list of entries, a block (`section` ...
`end`) as an entry with its own list, comments and blank lines kept where they are, every argument kept as its text (so a
number keeps its spelling: `0.5` never becomes `0.50`). It knows no line's meaning: a game's cooker reads the entries
(rac1's composer reads level.txt's lines today; rac1-native-game docs/mods.md, "Level mods"), so a new line kind needs no
change here. A line that does not come back the same from its parts (two spaces in a row, a tab, a `#` after the words)
is kept whole as `raw`: the round trip is always byte-identical, and `check` says how many lines needed it.

Entry shapes:
  {"comment": "<text after '#'>", "indent": "  "}       a comment line
  {"blank": true, "indent": ""}                            an empty line (its spaces kept)
  {"key": "moby", "args": ["500", "12", ...], "indent": ""}  a line: its first word, then its other words
  {"key": "section", "args": [...], "body": [...], "end": {"indent": ""}}   a block, up to its `end`
  {"raw": "<the line as it is>"}                           a line kept whole
The document: {"format": "rac-level-source", "version": 1, "eol_at_end": true, "entries": [...]}.
Line ends: "\\n" unless the document says "eol": "\\r\\n" (most of its lines are Windows'), which a new line gets too; a line that
ends the other way (a file with both) has its own "eol", a block's `end` in its "end".
"""
import json
import sys

BLOCKS = {"section"}  # the words that open a block closed by `end` (rac1's level.txt, format 3)


def _line_entry(line):
    stripped = line.lstrip(" ")
    indent = line[: len(line) - len(stripped)]
    if stripped == "":
        return {"blank": True, "indent": indent}
    if stripped.startswith("#"):
        return {"comment": stripped[1:], "indent": indent}
    words = stripped.split(" ")
    if any(w == "" for w in words) or "\t" in stripped or "#" in stripped or "\r" in stripped:
        return {"raw": line}
    return {"key": words[0], "args": words[1:], "indent": indent}


def parse(text):
    eol_at_end = text.endswith("\n")
    lines = text.split("\n")
    crlf = text.count("\r\n")
    eol = "\r\n" if 2 * crlf > len(lines) - 1 else "\n"
    last = None if eol_at_end else len(lines) - 1  # (the line with no end)
    if eol_at_end:
        lines.pop()
    root = []
    stack = [root]
    open_blocks = []
    for k, line in enumerate(lines):
        own = eol
        if k != last:
            own = "\r\n" if line.endswith("\r") else "\n"
            line = line[: len(line) - len(own) + 1]
        e = _line_entry(line)
        if own != eol:
            e["eol"] = own
        if e.get("key") == "end" and not e["args"] and open_blocks:
            block = open_blocks.pop()
            block["end"] = {k: e[k] for k in ("indent", "eol") if k in e}
            stack.pop()
            continue
        stack[-1].append(e)
        if e.get("key") in BLOCKS:
            e["body"] = []
            open_blocks.append(e)
            stack.append(e["body"])
    for block in open_blocks:  # (a block never closed: kept so, written back without an `end`)
        block["end"] = None
    doc = {"format": "rac-level-source", "version": 1, "eol_at_end": eol_at_end, "entries": root}
    if eol != "\n":
        doc["eol"] = eol
    return doc


def _write(entries, eol, out):
    """The lines and their ends, in turn."""
    for e in entries:
        if "raw" in e:
            line = e["raw"]
        elif e.get("blank"):
            line = e.get("indent", "")
        elif "comment" in e:
            line = e.get("indent", "") + "#" + e["comment"]
        else:
            line = e.get("indent", "") + " ".join([e["key"]] + list(e["args"]))
        out += (line, e.get("eol", eol))
        if "body" in e:
            _write(e["body"], eol, out)
            if e.get("end") is not None:
                out += (e["end"].get("indent", "") + "end", e["end"].get("eol", eol))


def write(doc):
    if doc.get("format") != "rac-level-source" or doc.get("version") != 1:
        raise ValueError("not a rac-level-source document of version 1")
    out = []
    _write(doc["entries"], doc.get("eol", "\n"), out)
    if not doc.get("eol_at_end", True):
        out = out[:-1]
    return "".join(out)


def _count_raw(entries):
    n = 0
    for e in entries:
        n += 1 if "raw" in e else 0
        n += _count_raw(e.get("body", []))
    return n


def main(argv):
    if len(argv) < 3 or argv[1] not in ("to-json", "to-text", "check"):
        print(__doc__.strip().split("\n\n")[0], file=sys.stderr)
        return 2
    cmd = argv[1]
    if cmd == "check":
        bad = 0
        for path in argv[2:]:
            data = open(path, "rb").read()
            text = data.decode("utf-8")
            doc = json.loads(json.dumps(parse(text)))  # (through JSON, as the editor stores it)
            back = write(doc).encode("utf-8")
            same = back == data
            bad += 0 if same else 1
            print(f"{path}: {'byte-identical' if same else 'DIFFERS'} ({len(text.splitlines())} lines, {_count_raw(doc['entries'])} kept whole)")
        return 1 if bad else 0
    src = open(argv[2], "rb").read().decode("utf-8")
    result = json.dumps(parse(src), ensure_ascii=False, indent=1) + "\n" if cmd == "to-json" else write(json.loads(src))
    if len(argv) > 3:
        open(argv[3], "wb").write(result.encode("utf-8"))
    else:
        sys.stdout.buffer.write(result.encode("utf-8"))  # (as bytes: Windows' text output would end each line its own way)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
