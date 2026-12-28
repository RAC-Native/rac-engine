#!/usr/bin/env python3
"""tests/cook: the players' tools (tools/cook, tools/codegen: a game's setup runs them) are read by Python 3.8, the oldest the games
ask for: no syntax newer than it, and no f-string with its own quotes, a backslash or a comment inside its braces (Python 3.12's).

    python3 tests/cook/test_python.py        (Python 3.12 or newer sees all of it, an older one what it cannot read itself)
"""
import ast
import io
import os
import sys
import tokenize

TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools")


def newer(text):
    """The lines with something Python 3.8 does not read: [(line, why)]."""
    try:
        ast.parse(text, feature_version=(3, 8))
    except SyntaxError as e:
        return [(e.lineno, e.msg)]
    if sys.version_info < (3, 12):
        return []
    bad, inside = [], []  # inside: the quotes of the f-strings open here
    for t in tokenize.generate_tokens(io.StringIO(text).readline):
        if t.type in (tokenize.FSTRING_START, tokenize.STRING):
            quote = t.string.lstrip("rRbBfFuU")
            quote = quote[:3] if quote[:3] in ('"""', "'''") else quote[:1]
            if quote in inside:
                bad.append((t.start[0], "the f-string's own quotes inside its braces"))
            if inside and "\\" in t.string:
                bad.append((t.start[0], "a backslash inside an f-string's braces"))
        if inside and t.type == tokenize.COMMENT:
            bad.append((t.start[0], "a comment inside an f-string's braces"))
        if t.type == tokenize.FSTRING_START:
            inside.append(quote)
        elif t.type == tokenize.FSTRING_END:
            inside.pop()
    return bad


def main():
    if sys.version_info >= (3, 12):  # (the check itself)
        assert newer("x = f'{a['b']}'\n") and newer("x = f'{\"\\n\".join(a)}'\n") and not newer("x = f'{a[\"b\"]} \\n'\n")
    bad = files = 0
    for part in ("cook", "codegen"):
        for d, _, names in os.walk(os.path.join(TOOLS, part)):
            for n in sorted(names):
                if n.endswith(".py"):
                    files += 1
                    path = os.path.join(d, n)
                    with open(path, encoding="utf-8") as f:
                        for line, why in newer(f.read()):
                            bad += 1
                            print(f"{os.path.relpath(path, TOOLS)}:{line}: {why}")
    print(f"{files} files, {bad} lines Python 3.8 does not read")
    return bad != 0


sys.exit(main())
