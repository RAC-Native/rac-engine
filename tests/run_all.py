#!/usr/bin/env python3
"""tests/run_all.py: every test that needs no game, built and run here (Linux, macOS, Windows); non-zero if one fails.

    python3 tests/run_all.py                     all of them (a few minutes)
    python3 tests/run_all.py memcard input       only these directories
    python3 tests/run_all.py --sanitize          with the address and undefined behaviour checks (GCC, Clang)
    python3 tests/run_all.py --cmake=-DCMAKE_TOOLCHAIN_FILE=<file>    another compiler, or Windows' programs through Wine
                                                 (the file's CMAKE_CROSSCOMPILING_EMULATOR; LC_ALL a UTF-8 one)

A directory with a CMakeLists.txt is built by itself and run by ctest; one with only test_*.py files runs them; one with only a run.sh is
named below if it asks for no game, no disc and no GPU (those take a shell, so not on Windows). A test skipped (no Python) is said, not
failed. Not as root: ps2's memory card is refused a folder, and root is never. d3d12 on Windows takes the DXC a game's setup fetched
(<game>/.toolchain/dxc: the game that holds this engine, or one beside it), and is left out, with a line, when there is none.
The builds and logs stay in --out (default: rac-engine-tests in the temporary directory), so a second run builds only what changed.
"""
import argparse
import concurrent.futures
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time

TESTS = pathlib.Path(__file__).resolve().parent
ENGINE = TESTS.parent
ASK_MORE = {"build", "vk"}  # (a game's description, the Vulkan headers and volk: named with their --cmake, or left out)
NEED_A_GAME = {"test_gameplay_model.py"}  # (its disc on the command line)
SCRIPTS = {"facade": [ENGINE], "ps2": [ENGINE], "scene": [ENGINE], "sound": [ENGINE],
           "profiler_replay": ["-", ENGINE, TESTS / "profiler_replay/rac2/rac_game/profiler_zones.def"]}


def find_dxc():
    """The folder of the DXC a game's setup fetched (tools/rac_setup/windows/toolchain.ps1), or None."""
    games = [ENGINE.parent, *sorted(ENGINE.parent.iterdir())]
    # (os.path's: False for a folder that may not be read, as some of a Windows home are)
    return next((d for d in (g / ".toolchain/dxc/bin/x64" for g in games) if os.path.isfile(d / "dxc.exe")), None)


def python_tests(name):
    return sorted(p for p in (TESTS / name).glob("test_*.py") if p.name not in NEED_A_GAME)


def directories():
    names = {p.parent.name for p in TESTS.glob("*/CMakeLists.txt")} | {p.parent.name for p in TESTS.glob("*/test_*.py")}
    return sorted(names | (SCRIPTS.keys() if os.name != "nt" else set()))


def commands(name, args):
    if not (TESTS / name / "CMakeLists.txt").exists():
        if name not in SCRIPTS:
            return [[sys.executable, p] for p in python_tests(name)]
        return [["bash", TESTS / name / "run.sh", *SCRIPTS[name]]]
    build = args.out / name
    configure = ["cmake", "-S", TESTS / name, "-B", build, f"-DCMAKE_BUILD_TYPE={args.config}"]
    if shutil.which("ninja") and not (build / "CMakeCache.txt").exists():
        configure += ["-G", "Ninja"]
    if args.sanitize:
        flags = "-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
        configure += [f"-DCMAKE_C_FLAGS={flags}", f"-DCMAKE_CXX_FLAGS={flags}"]
    if name == "d3d12" and args.dxc:
        configure.append(f"-DDXC_DIR={args.dxc.as_posix()}")
    return [configure + args.cmake,
            ["cmake", "--build", build, "--config", args.config, "--parallel", "2"],
            ["ctest", "--test-dir", build, "-C", args.config, "--output-on-failure", "--timeout", str(args.timeout)]]


def run(name, args):
    start = time.monotonic()
    log = args.out / f"{name}.log"
    ok = True
    with open(log, "wb") as f:
        for command in commands(name, args):
            command = [str(c) for c in command]
            f.write((" ".join(command) + "\n").encode())
            f.flush()
            try:
                ok = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT).returncode == 0
            except OSError as e:  # (no cmake, no bash)
                f.write(f"{e}\n".encode())
                ok = False
            if not ok:
                break
    return name, ok, time.monotonic() - start, log


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*", metavar="directory", help="of tests/ (default: all)")
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.gettempdir()) / "rac-engine-tests")
    parser.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2), help="directories at once")
    parser.add_argument("--config", default="Release", help="CMake's build type")
    parser.add_argument("--timeout", type=int, default=300, help="seconds for one test")
    parser.add_argument("--sanitize", action="store_true")
    parser.add_argument("--cmake", action="append", default=[], metavar="ARG", help="given to each configure (repeatable)")
    args = parser.parse_args()
    known = directories()
    unknown = [n for n in args.names if n not in known]
    if unknown:
        parser.error(f"no such tests: {' '.join(unknown)} (there are: {' '.join(known)})")
    names = list(args.names) or [n for n in known if n not in ASK_MORE]
    args.dxc = None
    if os.name == "nt" and "d3d12" in names and not any("DXC" in c for c in args.cmake):
        args.dxc = find_dxc()
        if args.dxc is None:
            names.remove("d3d12")
            print("skip d3d12: no DXC (a game's setup fetches it; or --cmake=-DRAC_D3D12_DXC=<dxc.exe>)", flush=True)
    if args.sanitize or args.cmake:  # (another build: not over the plain one)
        args.out = args.out / re.sub(r"\W+", "_", " ".join(["sanitize"] * args.sanitize + args.cmake)).strip("_")[-80:]
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)

    failed = []
    with concurrent.futures.ThreadPoolExecutor(max(1, args.jobs)) as pool:
        for done in concurrent.futures.as_completed([pool.submit(run, n, args) for n in names]):
            name, ok, seconds, log = done.result()
            text = log.read_text(errors="replace")
            skipped = re.findall(r"Test +#\d+: (\S+) .*Skipped", text)
            print(f"{'ok  ' if ok else 'FAIL'} {name} ({seconds:.0f} s){' skipped: ' + ' '.join(skipped) if skipped else ''}", flush=True)
            if not ok:
                failed.append((name, log, text))
    for name, log, text in failed:
        print(f"\n== {name}: {log}\n" + "\n".join(text.splitlines()[-30:]))
    print(f"\n{len(names) - len(failed)} of {len(names)} passed" + (f"; failed: {' '.join(sorted(n for n, _, _ in failed))}" if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
