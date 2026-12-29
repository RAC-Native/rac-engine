#!/usr/bin/env python3
"""A game's PS5 program and files, from a game folder already set up on this computer (tools/setup.py --ps5):

    python3 tools/setup.py --ps5 [--out DIR] [--send ADDRESS[:PORT][/FOLDER]] [-j N] [--no-build] [--here]

It builds the game for the PS5 and puts what the console needs of it, as games/<id>/ of the launcher's app (PPSA99402), in DIR
and/or on the console by FTP (port 2121 and /data/homebrew/PPSA99402 unless said). The launcher's app must be on the console
already. On the console only games/<id>/ is written; saves, settings and disc images are elsewhere in the app, and are not touched.
What was sent is remembered there (sent.json): the next time only what changed goes, and only files it sent itself are removed.

The build needs Linux and a set of tools: it runs in a Docker container, which reads this folder and writes only build-ps5/ in it
(--here: on this Linux computer instead, with the packages of the Dockerfile beside). The first time takes up to half an hour more: the
tools and the Vulkan driver are built, and kept in the Docker volume rac-ps5 for every game.

Exit status: 1 (the build, or anything else), 3 (no Docker), 4 (Docker is not running), 5 (the console does not answer, or the
connection was lost), 6 (the launcher's app is not there on the console), 7 (the game is not set up on this computer).
"""
import argparse
import ftplib
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP = "PPSA99402"
VOLUME = "rac-ps5"
RECORD = "sent.json"
CHUNK = 1 << 20


class Stop(Exception):
    def __init__(self, text, code=1):
        super().__init__(text)
        self.code = code


def step(n, text):
    print(f"\n[{n}/5] {text}", flush=True)


class Percent:
    def __init__(self):
        self.last = -1

    def show(self, part, whole):
        now = int(100 * part / whole) if whole else 100
        if now != self.last:
            self.last = now
            print(f"  {now:3d}%", flush=True)


# ---- the build ----
def find_docker():
    """Docker's program (an app started from the desktop does not have the shell's PATH)"""
    places = ["/usr/local/bin/docker", "/opt/homebrew/bin/docker", "/Applications/Docker.app/Contents/Resources/bin/docker",
              os.path.expandvars(r"%ProgramFiles%\Docker\Docker\resources\bin\docker.exe")]
    docker = shutil.which("docker") or next((p for p in places if Path(p).is_file()), None)
    if not docker:
        raise Stop("The PS5's program is built in a Docker container, and Docker is not installed: https://www.docker.com/products/docker-desktop/", 3)
    # (Docker's own helpers are beside it)
    os.environ["PATH"] = os.environ.get("PATH", "") + os.pathsep + str(Path(docker).parent)
    if subprocess.run([docker, "info"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
        raise Stop("Docker is not running: open Docker Desktop, wait until it is ready, then try again.", 4)
    return docker


def make_image(docker, name, file):
    """The image's build, with what apt is doing as a percentage: each package fetched, unpacked, set up"""
    print("  The compiler for the PS5 and its graphics driver are made with Linux tools, so they go in a Docker container of their", flush=True)
    print("  own: nothing is installed on this computer. It takes a few minutes, the first time only.", flush=True)
    p = subprocess.Popen([docker, "build", "--progress=plain", "-t", name, "-"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    p.stdin.write(file)
    p.stdin.close()
    percent, lines, packages, done, phase = Percent(), [], 0, 0, ""
    for raw in p.stdout:
        line = raw.decode("utf-8", "replace").rstrip()
        lines = (lines + [line])[-200:]
        told = ""
        if "load metadata for" in line or "[1/2] FROM" in line:
            told = "Downloading Ubuntu"
        elif m := re.search(r"(\d+) newly installed", line):
            packages = int(m[1])
        elif m := re.search(r"Need to get ([\d.,]+ \w+)", line):
            told = f"Downloading {packages} packages ({m[1]})"
        elif "exporting to image" in line:
            told = "Saving the container's image"
        elif packages and (m := re.search(r" (Get:\d+|Unpacking|Setting up) ", line)):
            told = "" if m[1].startswith("Get") else "Installing the packages"
            done += 1
            percent.show(min(done, 3 * packages), 3 * packages)
        if told and told != phase:
            phase = told
            print(f"  {told}", flush=True)
    if p.wait():
        raise Stop("Docker could not make the Linux container:\n" + "\n".join(lines[-15:]))


def image(docker):
    file = (HERE / "Dockerfile").read_bytes().replace(b"\r\n", b"\n")
    name = f"rac-ps5:{zlib.crc32(file):08x}"
    if subprocess.run([docker, "image", "inspect", name], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
        make_image(docker, name, file)
    else:
        print("  Ready, from an earlier time", flush=True)
    return name


def followed(cmd, log, env=None):
    """Runs the build: its @step and @say lines and ninja's progress shown, everything in the log, the errors at the end"""
    percent = Percent()
    with open(log, "w", encoding="utf-8") as f:
        p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
        lines = []
        for raw in p.stdout:
            line = raw.decode("utf-8", "replace").rstrip()
            f.write(line + "\n")
            m = re.match(r"\[(\d+)/(\d+)\]", line)
            if line.startswith("@step tools"):
                step(3, "Preparing the PS5's compiler and graphics driver")
            elif line.startswith("@step game"):
                step(4, "Building the game for the PS5")
                percent = Percent()
            elif line.startswith("@say "):
                print("  " + line[5:], flush=True)
                percent = Percent()
            elif m:
                if int(m[2]) > 20:  # (not the small parts of the tools)
                    percent.show(int(m[1]), int(m[2]))
            lines = (lines + [line])[-2000:]
        code = p.wait()
    if code:
        said = [l for l in lines if re.search(r"error|FAILED|Killed|No space", l)][:8] or lines[-8:]
        killed = "\n(The compiler ran out of memory: give Docker more in its settings, or use -j 1.)" if any("Killed" in l for l in lines) else ""
        raise Stop("The build did not end. All of it is in %s:\n%s%s" % (log, "\n".join("  " + l[:300] for l in said), killed))


def build(root, id, generated, options, script, args):
    out = root / "build-ps5" / "app"
    out.mkdir(parents=True, exist_ok=True)
    log = root / "build-ps5" / "build.log"
    env = {"JOBS": str(args.jobs)} if args.jobs else {}
    if script:
        env["GAME_BUILD"] = script

    def told(folder):
        return [str(folder), *options] if script else [f"-D{id.upper()}_GENERATED_SRC={folder}", *options]
    if args.here:
        if platform.system() != "Linux":
            raise Stop("--here is for Linux: without it the build runs in Docker.")
        work = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "rac-ps5"
        if args.work:
            work = Path(args.work).expanduser().resolve()
        work.mkdir(parents=True, exist_ok=True)
        cmd = ["bash", str(HERE / "inside.sh"), str(root), id, str(work), str(out), *told(generated)]
        followed(cmd, log, os.environ | env)
        return out
    docker = find_docker()
    step(2, "Preparing the Linux container that builds for the PS5")
    name = image(docker)
    # (a build whose window was closed may still be there)
    subprocess.run([docker, "rm", "-f", f"rac-ps5-{id}"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if hasattr(os, "getuid"):
        env["HOST_IDS"] = f"{os.getuid()}:{os.getgid()}"
    cmd = [docker, "run", "--rm", "--init", "--name", f"rac-ps5-{id}",
           "--mount", f"type=bind,source={root},target=/game,readonly", "--mount", f"type=bind,source={generated},target=/generated,readonly",
           "--mount", f"type=bind,source={out},target=/out", "--mount", f"type=volume,source={VOLUME},target=/work"]
    for k, v in env.items():
        cmd += ["-e", f"{k}={v}"]
    followed(cmd + [name, "bash", "/game/engine/tools/ps5/inside.sh", "/game", id, "/work", "/out", *told("/generated")], log)
    return out


# ---- the files ----
def tree(files):
    """[(path in the game's folder, the file here)]: the files and folders the game named, the program last"""
    found = {}
    for to, source in files:
        if source.is_dir():
            for p in sorted(source.rglob("*")):
                if p.is_file() and p.name not in (".DS_Store", "Thumbs.db"):
                    found[f"{to}/{p.relative_to(source).as_posix()}"] = p
        elif source.is_file():
            found[to] = source
        else:
            raise Stop(f"{source} is missing: run the setup again.", 7)
    return sorted(found.items(), key=lambda f: (f[0].endswith(".bin") and "/" not in f[0], f[0]))


def digest(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        while b := f.read(CHUNK):
            h.update(b)
    return h.hexdigest()


def copy(files, id, to):
    app = to if to.name == APP else to / APP
    folder = app / "games" / id
    whole = sum(p.stat().st_size for _, p in files)
    have = sum(p.stat().st_size for f, p in files if (folder / f).is_file())
    to.mkdir(parents=True, exist_ok=True)
    if shutil.disk_usage(to).free < whole - have + (64 << 20):
        raise Stop(f"{to}: {whole / 1e6:.0f} MB are needed there.")
    done, copied, percent = 0, 0, Percent()
    for f, p in files:
        at, size = folder / f, p.stat().st_size
        if not (at.is_file() and at.stat().st_size == size and digest(at) == digest(p)):
            at.parent.mkdir(parents=True, exist_ok=True)
            new = at.with_name(at.name + ".new")
            shutil.copyfile(p, new)
            os.replace(new, at)
            copied += 1
        done += size
        percent.show(done, whole)
    print(f"  {copied} files copied, {len(files) - copied} already there: {app}")
    print(f"  Copy {APP} over the one in the console's /data/homebrew, with the app closed.")


# ---- the console ----
def address(text):
    m = re.fullmatch(r"([A-Za-z0-9][A-Za-z0-9.-]*)(?::(\d{1,5}))?(/[^\0\r\n]*)?", text.strip())
    if not m:
        raise Stop(f"{text}: not an address (for example 192.168.1.20, or 192.168.1.20:2121/data/homebrew/{APP})", 5)
    return m[1], int(m[2] or 2121), (m[3] or f"/data/homebrew/{APP}").rstrip("/")


def plain_sizes(ftp):
    """ftpsrv tells a console program's size as it would be unsigned, unless its SELF mode is off (a switch, this connection's)"""
    for _ in range(2):
        try:
            if "enabled" not in ftp.sendcmd("SELF"):
                return
        except ftplib.error_perm:
            return  # (another server: no such thing)


class Console:
    def __init__(self, text):
        host, port, self.app = address(text)
        self.ftp = ftplib.FTP()
        try:
            self.ftp.connect(host, port, timeout=30)
            self.ftp.login()
            self.ftp.voidcmd("TYPE I")
        except (OSError, OverflowError, EOFError, ftplib.Error) as e:
            raise Stop(f"{host}, port {port}: no FTP server answers ({e}). Start the console's one, and check the address.", 5)
        plain_sizes(self.ftp)
        if self.size(f"{self.app}/eboot.bin") is None:
            raise Stop(f"The launcher's app is not in {self.app} on the console: copy it there first, or give its folder after the address.", 6)
        self.made = set()

    def size(self, path):
        try:
            return self.ftp.size(path)
        except ftplib.error_perm:
            return None

    def folder(self, path):
        at = self.app
        for part in path.split("/"):
            at += "/" + part
            if at not in self.made:
                try:
                    self.ftp.mkd(at)
                except ftplib.error_perm:
                    pass  # (there already)
                self.made.add(at)

    def read(self, path):
        data = bytearray()
        try:
            self.ftp.retrbinary(f"RETR {path}", data.extend)
        except ftplib.error_perm:
            return b""
        return bytes(data)

    def remove(self, path):
        try:
            self.ftp.delete(path)
        except ftplib.error_perm:
            pass

    def write(self, path, data, size, sent=None):
        """Beside the old file first, which it then replaces: a connection lost half way leaves the old one"""
        self.ftp.storbinary(f"STOR {path}.new", data, blocksize=CHUNK, callback=(lambda b: sent(len(b))) if sent else None)
        self.ftp.voidcmd("TYPE I")
        there = self.size(path + ".new")
        if there is not None and there != size:
            raise Stop(f"{path}: {there} bytes of {size} arrived.", 5)
        self.remove(path)
        self.ftp.rename(path + ".new", path)


def send(files, id, console):
    import io
    base = f"{console.app}/games/{id}"
    console.folder(f"games/{id}")
    try:
        record = json.loads(console.read(f"{base}/{RECORD}") or b"{}")
        record = {str(k): str(v) for k, v in record.items()}
    except (ValueError, AttributeError):
        record = {}
    print("  Looking for what changed", flush=True)
    sums = {f: digest(p) for f, p in files}
    due = [(f, p) for f, p in files if record.get(f) != sums[f]]
    whole, done, percent = sum(p.stat().st_size for _, p in due), 0, Percent()
    print(f"  {len(due)} files to send ({whole / 1e6:.0f} MB), {len(files) - len(due)} already on the console", flush=True)

    def remember():
        text = json.dumps(record, indent=0).encode()
        console.write(f"{base}/{RECORD}", io.BytesIO(text), len(text))

    def more(n):
        nonlocal done
        done += n
        percent.show(done, whole)

    last = time.monotonic()
    for f, p in due:
        if "/" in f:
            console.folder(f"games/{id}/{f.rpartition('/')[0]}")
        with open(p, "rb") as data:
            console.write(f"{base}/{f}", data, p.stat().st_size, more)
        record[f] = sums[f]
        if time.monotonic() - last > 20:  # (a run that stops goes on from here)
            remember()
            last = time.monotonic()
    gone = [f for f in record if f not in sums]
    for f in gone:
        if ".." not in f.split("/"):
            console.remove(f"{base}/{f}")
        del record[f]
    if due or gone:
        remember()
    print("  The console has it all: start the app again.")


def main(argv, root, id, generated, current, files, options=(), script=None):
    """root: the game's repository; generated: its code made from the disc, `current` when it is of these sources; files: what the
    console needs besides the program, [(path in the game's folder, file or folder here)]; options: CMake's;
    script: the game's own build script, in its repository, when it is not title/build.sh (it gets the generated code's folder first)"""
    ap = argparse.ArgumentParser(prog="setup.py --ps5", description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", help=f"put the files in this folder ({APP}/games/{id}), to copy to the console")
    ap.add_argument("--send", metavar="ADDRESS", help="send what changed to the console by FTP: its address, [:port][/the app's folder]")
    ap.add_argument("-j", "--jobs", type=int, help="parallel jobs (default: by the memory there is)")
    ap.add_argument("--no-build", action="store_true", help="the program of the last build")
    ap.add_argument("--here", action="store_true", help="build on this Linux computer, without Docker")
    ap.add_argument("--work", help="with --here: where the tools and the build are kept (default ~/.cache/rac-ps5)")
    args = ap.parse_args(argv)
    try:
        step(1, "Checking the game's folder")
        if not current:
            raise Stop("The game's code made from your disc is missing or of another version: install or update the game here first.", 7)
        tree(files)
        if args.send:  # (before a long build: is the console there?)
            Console(args.send).ftp.close()
        out = root / "build-ps5" / "app"
        if not args.no_build:
            out = build(root, id, Path(generated).resolve(), list(options), script, args)
        program = out / "games" / id / f"{id}.bin"
        if not program.is_file():
            raise Stop(f"No {program}: build it first (without --no-build).")
        step(5, "The files for the console")
        all_files = tree([*files, (f"{id}.bin", program)])
        if args.out or not args.send:
            copy(all_files, id, Path(args.out).expanduser().resolve() if args.out else root / "build-ps5" / "to-copy")
        if args.send:
            send(all_files, id, Console(args.send))
        return 0
    except Stop as e:
        print(f"\n{e}", file=sys.stderr)
        return e.code
    except (EOFError, ftplib.Error, ConnectionError, TimeoutError) as e:
        print(f"\nThe connection to the console was lost ({e or type(e).__name__}). Run it again: it goes on from there.", file=sys.stderr)
        return 5
