#!/usr/bin/env python3
"""tools/checks/games_compile.py - do the games' dev branches compile with this engine? No disc needed.

    python3 tools/checks/games_compile.py                      this checkout, as it is, against every game's origin/dev
    python3 tools/checks/games_compile.py rac2 rac3            these games only
    python3 tools/checks/games_compile.py --ref origin/main    another branch of the games
    python3 tools/checks/games_compile.py --game rac2=<folder> where a game's clone is, when it is not beside this one

For an engine change before it lands in dev: a name added to a public header, or changed there, can break a game that pins an older engine
as soon as it takes the new one (rac2 and `cast_view`, #145). Each game's branch is taken out of its clone into a folder of its
own (the clone is only fetched; its files and branches stay as they are), with a copy of this engine as its engine/ and the version it
asks for set to this one's, as a new pin does. It is configured without the code made from the disc, and every object is compiled, nothing
linked. A game that fails is tried again with the engine it pins, only where it failed: what fails there too is not this change's doing.

Not covered: the code made from the disc, the link, the other systems (it says what this machine's compiler says), the game itself.
A game whose clone is not found is left out, and named (Deadlocked's repository is private). The clones are looked for by
their `origin` beside this checkout (or its clone, for a worktree), then in $RAC_GAMES_DIR. What the games' own builds need has to be installed (SDL3, Vulkan, OpenGL, glslc,
...; cmake's own variables are read: CMAKE_PREFIX_PATH, CC, CXX).

Exit: 0 every game looked at compiles; 1 one does not; 2 none could be looked at.
"""
import argparse
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

ENGINE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# the game: its repository, and what configures it without the code made from the disc
GAMES = {
    # (-O1: its native VU1 programs are templates inlined whole; at -O0 one file alone takes 14 GB)
    "rac1": ("rac1-native-game", ["-DRAC1_NO_GENERATED=ON", "-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG"]),
    "rac2": ("rac2-native-game", ["-DRAC2_GEN_ANY=ON"]),  # (no such switch: an empty translation, see no_code)
    "rac3": ("rac3-native-game", ["-DRAC3_NO_GENERATED=ON"]),
    "deadlocked": ("deadlocked-native-game", ["-DDL_NO_GENERATED=ON"]),
}
SHOWN = 12  # (errors a game)


def run(args, **kw):
    return subprocess.run([str(a) for a in args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", **kw)


def git(where, *args):
    r = subprocess.run(["git", "-C", where, *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return r.stdout if r.returncode == 0 else None


def line(where, *args):
    out = git(where, *args)
    return out.decode("utf-8", "replace").strip() if out is not None else ""


def find_clones(given):
    """game -> its clone: the ones given, else the folders beside this checkout (and in $RAC_GAMES_DIR) by their origin"""
    found = dict(given)
    main = os.path.join(ENGINE, line(ENGINE, "rev-parse", "--git-common-dir"))  # (this one may be a worktree elsewhere: its clone's .git)
    for base in (os.path.dirname(ENGINE), os.path.dirname(os.path.dirname(os.path.normpath(main))), os.environ.get("RAC_GAMES_DIR", "")):
        if not base or not os.path.isdir(base):
            continue
        for name in sorted(os.listdir(base)):
            path = os.path.join(base, name)
            if not os.path.isdir(os.path.join(path, ".git")):  # (a worktree's is a file: its clone is found on its own)
                continue
            origin = re.sub(r"\.git$", "", line(path, "remote", "get-url", "origin")).lower()
            for game, (repo, _) in GAMES.items():
                if origin.endswith("/" + repo):
                    found.setdefault(game, path)
    return found


def take_out(clone, commit, to):
    data = git(clone, "archive", "--format=tar", commit)
    if data is None:
        return False
    os.makedirs(to)
    with tarfile.open(fileobj=io.BytesIO(data)) as t:
        if hasattr(tarfile, "data_filter"):
            t.extractall(to, filter="data")
        else:
            t.extractall(to)
    return True


def put_engine(source, pinned=""):
    """this checkout's files (or its commit `pinned`) as the game's engine/, and the game's pinned version set to that engine's"""
    to = os.path.join(source, "engine")
    shutil.rmtree(to, ignore_errors=True)  # (an empty folder, the submodule's)
    if pinned:
        if not take_out(ENGINE, pinned, to):
            return False
    else:  # (as they are: changes not committed and new files too)
        for f in filter(None, (git(ENGINE, "ls-files", "-z", "--cached", "--others", "--exclude-standard") or b"").decode("utf-8", "surrogateescape").split("\0")):
            if os.path.isfile(os.path.join(ENGINE, f)):
                os.makedirs(os.path.dirname(os.path.join(to, f)), exist_ok=True)
                shutil.copy2(os.path.join(ENGINE, f), os.path.join(to, f))
        with open(os.path.join(to, "CMakeLists.txt"), encoding="utf-8") as f:
            version = re.search(r"project\(rac-engine VERSION ([0-9.]+)", f.read())
        lists = os.path.join(source, "CMakeLists.txt")
        with open(lists, encoding="utf-8", newline="") as f:
            text = f.read()
        if version:
            text = re.sub(r"(set\(RAC_GAME_ENGINE_VERSION )[0-9.]+", lambda m: m.group(1) + version.group(1), text)
            with open(lists, "w", encoding="utf-8", newline="") as f:
                f.write(text)
    return True


def configure(game, source, build):
    if game == "rac2":  # (its sources that go with the translated code are built only when there is one: an empty one)
        os.makedirs(os.path.join(build, "gen"), exist_ok=True)
        for name in ("images.cpp", "sources.txt"):
            with open(os.path.join(build, "gen", name), "w", encoding="ascii"):
                pass
    return run(["cmake", "-S", source, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
                "-DCMAKE_C_FLAGS_RELEASE=-O0 -DNDEBUG", "-DCMAKE_CXX_FLAGS_RELEASE=-O0 -DNDEBUG", *GAMES[game][1]])


def objects(build):
    with open(os.path.join(build, "compile_commands.json"), encoding="utf-8") as f:
        return sorted({os.path.relpath(os.path.join(c["directory"], c["output"]), build).replace(os.sep, "/") for c in json.load(f)})


def compile_all(build, names, jobs):
    """(the output, the objects that failed)"""
    out = []
    # (a command line has a length: a few hundred objects at a time)
    for k in range(0, len(names), 300):
        out.append(run(["ninja", "-C", build, "-k", "0", *(["-j", jobs] if jobs else []), *names[k:k + 300]]))
    text = "\n".join(r.stdout for r in out)
    failed = [w for m in re.finditer(r"^FAILED: (?:\[code=\d+\] )?(.+)$", text, re.M) for w in m.group(1).split()]
    if any(r.returncode for r in out) and not failed:
        failed = ["?"]
    return text, failed


def errors(text, source):
    """the compiler's errors, each once, with the paths as the game has them (the engine's under engine/)"""
    seen = []
    for m in re.finditer(r"^(.+?:\d+(?::\d+)?): (?:fatal )?error: (.*)$", text, re.M):
        where = m.group(1).replace("\\", "/").replace(source.replace("\\", "/") + "/", "")
        e = "%s: %s" % (where, m.group(2))
        if e not in seen:
            seen.append(e)
    return seen


def check(game, clone, a, work):
    """"" when it compiles, else why not"""
    if not a.offline and git(clone, "fetch", "-q", "origin") is None:
        print("  (could not fetch: its branches as this machine last saw them)")
    commit = line(clone, "rev-parse", "--verify", "-q", a.ref + "^{commit}")
    if not commit:
        return "%s is not in %s" % (a.ref, clone)
    pinned = (line(clone, "ls-tree", commit, "engine").split() + [""] * 3)[2]
    print("  %s, %s; it pins engine %s" % (a.ref, line(clone, "log", "-1", "--format=%h %s", commit)[:90], line(ENGINE, "describe", "--tags", "--always", pinned) or pinned[:9]))
    source, build = os.path.join(work, game), os.path.join(work, game + "-build")
    if not take_out(clone, commit, source):
        return "its files could not be read from " + clone
    put_engine(source)
    r = configure(game, source, build)
    if r.returncode:
        at = r.stdout.find("CMake Error")
        print("    " + r.stdout[max(0, at):].strip().replace("\n", "\n    ")[:1500])
        return "it does not configure (above)"
    names = objects(build)
    text, failed = compile_all(build, names, a.jobs)
    with open(os.path.join(work, game + ".log"), "w", encoding="utf-8") as f:
        f.write(text)
    if not failed:
        print("  compiles: %d objects" % len(names))
        return ""
    found = errors(text, source)
    for e in found[:SHOWN]:
        print("    " + e)
    if len(found) > SHOWN or not found:
        print("    %s: %s" % ("%d more" % (len(found) - SHOWN) if found else "no error line", os.path.join(work, game + ".log")))
    why = "%d of %d objects do not compile" % (len(failed), len(names))
    source, build = os.path.join(work, game + "-pinned"), os.path.join(work, game + "-pinned-build")
    if pinned and take_out(clone, commit, source) and put_engine(source, pinned) and configure(game, source, build).returncode == 0:
        there = set(objects(build))
        bad = compile_all(build, [o for o in failed if o in there], a.jobs)[1]
        why += "; with the engine it pins " + ("they do: this engine breaks it" if not bad else "too, all" if len(bad) == len(failed) else "%d do not either" % len(bad))
    return why


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], epilog=__doc__.split("\n\n", 1)[1], formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("games", nargs="*", metavar="GAME", help="of %s (default: all)" % ", ".join(GAMES))
    p.add_argument("--ref", default="origin/dev", help="the games' branch or commit (default: origin/dev)")
    p.add_argument("--game", action="append", default=[], metavar="GAME=FOLDER", help="a game's clone")
    p.add_argument("--offline", action="store_true", help="do not fetch the games' branches first")
    p.add_argument("-j", "--jobs", type=int, default=0, help="objects at once (default: ninja's)")
    p.add_argument("--keep", metavar="FOLDER", help="work there and leave it (an empty or a new folder); else a temporary one, kept only after a failure")
    a = p.parse_args()
    given = dict(g.split("=", 1) for g in a.game if "=" in g)
    unknown = [g for g in [*a.games, *given] if g not in GAMES]
    if unknown or any("=" not in g for g in a.game):
        p.error("a game is one of %s" % ", ".join(GAMES))
    for tool in ("cmake", "ninja", "git"):
        if not shutil.which(tool):
            p.error(tool + " is not installed")
    if a.keep and os.path.isdir(a.keep) and os.listdir(a.keep):
        p.error(a.keep + " is not empty")
    work = os.path.abspath(a.keep) if a.keep else tempfile.mkdtemp(prefix="games-compile-")
    os.makedirs(work, exist_ok=True)

    print("engine: %s%s" % (line(ENGINE, "log", "-1", "--format=%h %s")[:90], " and the changes not committed" if line(ENGINE, "status", "--porcelain", "-uno") else ""))
    clones, results = find_clones(given), {}
    for game in a.games or GAMES:
        print("\n%s" % game, flush=True)
        if game not in clones:
            results[game] = None
            print("  left out: no clone of %s found (--game %s=<folder>)" % (GAMES[game][0], game))
            continue
        results[game] = check(game, clones[game], a, work)
        sys.stdout.flush()
    print()
    for game, why in results.items():
        print("%-11s %s" % (game, "NOT CHECKED (no clone)" if why is None else "ok" if not why else "FAILS: " + why))
    bad = any(results.values())
    if not a.keep and not bad:
        shutil.rmtree(work, ignore_errors=True)
    elif bad:
        print("the whole output: %s" % os.path.join(work, "<game>.log"))
    return 1 if bad else 0 if any(why is not None for why in results.values()) else 2


if __name__ == "__main__":
    sys.exit(main())
