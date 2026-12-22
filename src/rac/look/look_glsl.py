"""rac/look/glsl.h's GLSL bodies for a game's shader generator (Python): bodies(path to the engine's src) -> {name: text},
the names as in the header (kAoBody, kMxaoCommon, ...), each text exactly the raw string's (it starts with a newline)."""
import pathlib
import re


def bodies(engine_src):
    text = (pathlib.Path(engine_src) / "rac" / "look" / "glsl.h").read_text()
    return dict(re.findall(r'inline constexpr const char\* (k\w+) = R"glsl\((.*?)\)glsl";', text, re.S))
