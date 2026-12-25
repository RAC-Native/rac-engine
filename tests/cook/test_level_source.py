#!/usr/bin/env python3
"""tests/cook: tools/cook/level_source.py's round trip on awkward inputs (python3 tests/cook/test_level_source.py)."""
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "tools", "cook"))
import level_source as ls  # noqa: E402

CASES = [
    "",
    "\n",
    "name A\n",
    "name A",                                     # no newline at the end
    "# c\n\n  \nhero 0 -67 0.5 1.571\n",          # a comment, an empty line, a line of spaces
    "section s remove\n  world quartu\n  # in\nend\nmoby 500 1 2 3\n",
    "section a\n  section b\n  end\nend\n",       # nested
    "section open\n  world x\n",                  # never closed
    "name  two spaces\n",                         # kept whole
    "name\ttab\n",
    "sky 0 # trailing comment\n",
    "end\n",                                      # an `end` with no block: a line
    "name A\r\nname B\r\n",                       # CRLF
    "name A\r\nname B",
    "name A\nname B\r",                           # a CR that ends no line: kept whole
    "\r\n",
    "# c\r\n\r\n  \r\nname  two spaces\r\nsection s r\r\n  world q\r\nend\r\nmoby 1\r\n",
    "a 1\r\nb 2\nc 3\r\nsection s\n  d 4\r\nend\nname  B\n",  # both
    "a 1\nsection s\r\n  d 4\nend\r\nb 2\n",
    "a 1\r\r\nb 2\n",
    "name.fr Arène de Daino\n",
]

fail = 0
for text in CASES:
    doc = json.loads(json.dumps(ls.parse(text)))
    back = ls.write(doc)
    if back != text:
        print(f"FAIL {text!r} -> {back!r}")
        fail += 1
doc = ls.parse("section s r\n  world q\nend\nmoby 1\n")
assert doc["entries"][0]["key"] == "section" and doc["entries"][0]["body"][0]["key"] == "world", doc
assert doc["entries"][1] == {"key": "moby", "args": ["1"], "indent": ""}, doc
# an edit through the structure: a moved object
doc["entries"][1]["args"] = ["2"]
assert ls.write(doc) == "section s r\n  world q\nend\nmoby 2\n"
# Windows' line ends: the same entries, a new line with the document's own end, a file with both each line as it was
win = ls.parse("section s r\r\n  world q\r\nend\r\nmoby 1\r\n")
assert win.pop("eol") == "\r\n" and win == ls.parse("section s r\n  world q\nend\nmoby 1\n"), win
win["eol"] = "\r\n"
win["entries"].append({"key": "moby", "args": ["3"], "indent": ""})
assert ls.write(win) == "section s r\r\n  world q\r\nend\r\nmoby 1\r\nmoby 3\r\n"
both = ls.parse("a 1\r\nb 2\nc 3\r\n")
both["entries"][1]["args"] = ["4"]
assert ls.write(both) == "a 1\r\nb 4\nc 3\r\n"
print("level_source: all cases passed" if fail == 0 else f"level_source: {fail} failed")
sys.exit(1 if fail else 0)
