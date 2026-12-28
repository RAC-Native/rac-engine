"""The GLSL bodies of rac/look's headers for a game's shader generator (Python): bodies(path to the engine's src) -> {name: text},
the names as in the headers (kAoBody, kMxaoCommon, kMatCommon, ...), each text exactly the raw string's (it starts with a newline).
Every src/rac/look/*glsl.h is read, in name order; a name is used once across them."""
import pathlib
import re


def bodies(engine_src):
    out = {}
    for h in sorted((pathlib.Path(engine_src) / "rac" / "look").glob("*glsl.h")):
        for name, text in re.findall(r'inline constexpr const char\* (k\w+) = R"glsl\((.*?)\)glsl";', h.read_text(), re.S):
            if name in out:
                raise ValueError(f"{h.name}: {name} is already in another header")
            out[name] = text
    return out
