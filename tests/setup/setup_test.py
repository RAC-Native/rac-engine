#!/usr/bin/env python3
"""tests/setup: tools/rac_setup with a toy game (CMakeLists.txt here says how to run it).

The toy game has the files every game carries, a setup of one step that "builds" src/toy.txt, and a pinned engine whose tools are
this checkout's. Each test makes its own folders; a server on this machine answers for GitHub.
"""
import contextlib
import hashlib
import http.server
import io
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
import zipfile
from unittest import mock

ENGINE = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
from rac_setup import console, disc, setup, system, update  # noqa: E402

FILES = ENGINE / "tools" / "rac_setup" / "game_files"
GIT = shutil.which("git")


def find_bash():
    """A bash of this system, for setup.sh. Windows has WSL's launchers too (System32's, the Store's), often first in PATH: another
    system, if any. There it is one in PATH that says it is MSYS2's or Git's, or the one beside git."""
    if os.name != "nt":
        return shutil.which("bash")
    places = [pathlib.Path(d) for d in os.environ.get("PATH", "").split(os.pathsep) if d]
    places += [up / "bin" for up in pathlib.Path(GIT).parents] if GIT else []
    for bash in (p / "bash.exe" for p in places):
        if not bash.is_file() or {"system32", "sysnative", "windowsapps"} & {part.lower() for part in bash.parts}:
            continue
        try:
            r = subprocess.run([str(bash), "-c", "echo $OSTYPE"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=60)
        except (OSError, subprocess.TimeoutExpired):
            continue
        if r.stdout.strip() in (b"msys", b"cygwin"):
            return str(bash)
    return None


BASH = find_bash()
POWERSHELL = shutil.which("pwsh") or shutil.which("powershell")
BOOT = "SCUS_123.45"

GAME = {
    "project": "toy-native", "title": "Toy", "repo": "RAC-Native/toy", "exe": "toy",
    "codegen_fingerprint": "TOY_CODEGEN", "build_inputs": ["src", "engine/CMakeLists.txt"],
    "discs": {BOOT: {"serial": "SCUS-12345", "region": "NTSC-U", "link": "toy-ntsc-u.iso"},
              "SCES_123.45": {"serial": "SCES-12345", "region": "PAL", "link": "toy-pal.iso"}},
    "needs": {"linux": [], "windows": [], "macos": []}, "wants": {}, "windows_packages": ["python"],
}

SETUP = '''
import os
import sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import engine_fetch
engine_fetch.before_setup(ROOT, sys.argv[1:])
sys.path.insert(0, os.path.join(ROOT, "engine", "tools"))
from rac_setup.setup import Setup

class Toy(Setup):
    def steps(self):
        return [("Building", self.make)]

    def generated_current(self):
        return True

    def make(self):
        with open(os.path.join(self.root, "src", "toy.txt")) as f:
            toy = f.read()
        if "broken" in toy:
            sys.exit("the toy does not build")
        with open(os.path.join(self.root, "engine", "CMakeLists.txt")) as f:
            toy += "engine " + f.read().split()[2] + "\\n"
        os.makedirs(self.build, exist_ok=True)
        with open(self.program("toy"), "w") as f:
            f.write(toy)

sys.exit(Toy(ROOT, engine_fetch).main())
'''


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data if isinstance(data, bytes) else data.encode())


def make_disc(path, boot=BOOT, elf=b"\x7fELF the boot"):
    """An ISO9660 image: SYSTEM.CNF and the boot ELF in its root."""
    cnf = f"BOOT2 = cdrom0:\\{boot};1\r\nVER = 1.00\r\n".encode()
    root = b""
    for name, lba, size in ((b"SYSTEM.CNF;1", 19, len(cnf)), (boot.encode() + b";1", 20, len(elf))):
        r = bytearray(33) + name
        r += b"\0" * (len(r) % 2)
        r[0], r[32] = len(r), len(name)
        struct.pack_into("<I", r, 2, lba)
        struct.pack_into("<I", r, 10, size)
        root += bytes(r)
    pvd = bytearray(2048)
    pvd[0:6] = b"\x01CD001"
    struct.pack_into("<I", pvd, 80, 16 + 5)
    struct.pack_into("<I", pvd, 158, 18)
    struct.pack_into("<I", pvd, 166, 2048)
    sectors = [bytes(pvd), b"", root, cnf, elf]
    write(path, b"\0" * (16 * 2048) + b"".join(s.ljust(2048, b"\0") for s in sectors))
    return path


def game_tree(engine_version, toy, more=None):
    """{path: bytes} of one version of the toy game."""
    tree = {p.relative_to(FILES).as_posix(): p.read_bytes() for p in FILES.rglob("*")
            if p.is_file() and "__pycache__" not in p.parts}
    tree["tools/setup.json"] = json.dumps(GAME).encode()
    tree["tools/setup.py"] = SETUP.encode()
    tree["CMakeLists.txt"] = f"set(RAC_GAME_ENGINE_VERSION {engine_version})\n".encode()
    tree["src/toy.txt"] = toy.encode()
    tree[".gitignore"] = b"/assets/\n/build/\n__pycache__/\n"
    tree[".gitattributes"] = b"* -text\n"
    tree.update({k: v.encode() for k, v in (more or {}).items()})
    return tree


def engine_tree(version):
    tree = {p.relative_to(ENGINE).as_posix(): p.read_bytes() for p in (ENGINE / "tools" / "rac_setup").rglob("*")
            if p.is_file() and "__pycache__" not in p.parts}
    tree["CMakeLists.txt"] = f"project(rac-engine VERSION {version} LANGUAGES CXX)\n".encode()
    tree[".gitignore"] = b"__pycache__/\n"
    tree[".gitattributes"] = b"* -text\n"
    return tree


def zipped(tree, top):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        for name, data in tree.items():
            info = zipfile.ZipInfo(f"{top}/{name}")
            info.external_attr = (0o100755 if name.endswith(".sh") else 0o100644) << 16
            z.writestr(info, data)
    return out.getvalue()


class GitHub(http.server.BaseHTTPRequestHandler):
    pages = {}  # {path: bytes}; anything else is a 404

    def do_GET(self):
        data = self.pages.get(self.path)
        self.send_response(404 if data is None else 200)
        self.send_header("Content-Length", str(len(data or b"")))
        self.end_headers()
        self.wfile.write(data or b"")

    def log_message(self, *args):
        pass


class Folder(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp(prefix="rac setup è "))  # (a space and a letter that is not ASCII)
        self.addCleanup(self.remove)

    def remove(self):
        def writable(function, path, _):  # (Windows: git's objects are read-only)
            os.chmod(path, 0o700)
            function(path)
        shutil.rmtree(self.tmp, onerror=writable)


class DiscTest(Folder):
    def test_read(self):
        iso = make_disc(self.tmp / "a.iso")
        boot, files = disc.boot_elf(iso)
        self.assertEqual(boot, BOOT)
        self.assertEqual(disc.read_file(iso, *files[boot]), b"\x7fELF the boot")

    def test_not_a_disc(self):
        write(self.tmp / "a.iso", b"x" * 40000)
        with self.assertRaises(ValueError):
            disc.boot_elf(self.tmp / "a.iso")

    def test_cut_short(self):
        iso = make_disc(self.tmp / "a.iso")
        write(iso, iso.read_bytes()[:20 * 2048 + 4])
        with self.assertRaises(ValueError):
            disc.read_file(iso, 20, 13)

    def test_the_images_are_never_lost(self):
        """An image of the player's own where the link goes: it stays when it is this one, is kept beside when it is another."""
        a, b = make_disc(self.tmp / "a.iso", elf=b"a"), make_disc(self.tmp / "game" / "toy.iso", elf=b"b")
        bytes_a, bytes_b = a.read_bytes(), b.read_bytes()
        self.assertTrue(disc.link(str(b), str(b)))
        self.assertEqual(b.read_bytes(), bytes_b)
        self.assertFalse(b.is_symlink())
        with contextlib.redirect_stdout(io.StringIO()):
            linked = disc.link(str(a), str(b))
        self.assertEqual((b.parent / "toy-1.iso").read_bytes(), bytes_b)
        self.assertEqual(a.read_bytes(), bytes_a)
        if linked:
            self.assertEqual(b.read_bytes(), bytes_a)
            self.assertTrue(disc.link(str(b), str(b)))  # (the link itself given as the image: it must not point at itself)
            self.assertEqual(b.read_bytes(), bytes_a)

    def test_the_same_image_twice(self):
        a, b = make_disc(self.tmp / "a.iso", elf=b"a"), make_disc(self.tmp / "game" / "toy.iso", elf=b"a")
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertTrue(disc.link(str(a), str(b)))
        self.assertFalse(b.is_symlink())
        self.assertEqual(sorted(p.name for p in b.parent.iterdir()), ["toy.iso"])

    def test_whole(self):
        iso = make_disc(self.tmp / "a.iso")
        self.assertEqual(disc.whole(str(iso)), BOOT)
        data = bytearray(iso.read_bytes())
        struct.pack_into("<I", data, 16 * 2048 + 80, len(data) // 2048 + 1)
        write(iso, bytes(data))
        self.assertIsNone(disc.whole(str(iso)))
        self.assertIsNone(disc.whole(str(self.tmp / "none.iso")))


class ConsoleTest(unittest.TestCase):
    def test_lost(self):
        class Gone:
            def write(self, text):
                raise OSError(233, "no process on the other end of the pipe")
            flush = isatty = lambda self: self.write("")
        out = console.Tolerant(Gone())
        with contextlib.redirect_stdout(out):
            print("lost", flush=True)
            console.warn("lost too")
        self.assertFalse(out.isatty())


class SystemTest(unittest.TestCase):
    def test_folder_names(self):
        for path, bad in ((r"C:\Games\Ratchet & Clank", "&"), (r"C:\a^b", "^"), (r"C:\a;b c", ";"), (r"C:\a(1)", "("),
                          (r"C:\My Games (1)\a, b=c", None), (r"C:\O'Neil\è", None)):
            self.assertEqual(system.bad_folder_char(path), bad, path)

    @unittest.skipIf(system.WINDOWS or system.MACOS, "Linux's check")
    def test_vulkan(self):
        # (vulkan.pc without the headers is Arch's loader package; the headers without a loader do not link)
        for header, pc, lib, want in ((0, 1, 0, False), (1, 0, 0, False), (0, 0, 1, False), (0, 1, 1, False), (1, 1, 0, True), (1, 0, 1, True)):
            with tempfile.TemporaryDirectory() as t:
                root = pathlib.Path(t)
                for there, file in ((header, "include/vulkan/vulkan.h"), (lib, "lib/x86_64-linux-gnu/libvulkan.so")):
                    if there:
                        (root / file).parent.mkdir(parents=True)
                        (root / file).touch()
                with mock.patch.object(system, "prefixes", return_value=[root]), mock.patch.object(system, "pkg_config", return_value=bool(pc)):
                    self.assertEqual(system.vulkan_ok(), want, (header, pc, lib))
                    self.assertEqual(system.missing({"needs": ["vulkan"]}, "needs") == [], want)

    def test_where_cmake_looks(self):
        with mock.patch.dict(os.environ, {"PATH": os.pathsep.join(["/x/bin", "/y/tools"]), "VULKAN_SDK": "/sdk", "CMAKE_PREFIX_PATH": "/p"}):
            self.assertEqual(system.prefixes(), [pathlib.Path(p) for p in ("/usr", "/usr/local", "/sdk", "/p", "/x")])

    def test_jobs(self):
        cores = os.cpu_count() or 1
        for total, gb, want in (("4", 3.0, 1), ("10", 3.0, min(cores, 2)), ("4096", 2.0, cores)):
            os.environ["RAC_SETUP_MEMORY_GB"] = total
            self.addCleanup(os.environ.pop, "RAC_SETUP_MEMORY_GB", None)
            self.assertEqual(system.auto_jobs(gb), want)


class MovedFolderTest(Folder):
    """forget_moved_build(), on a small CMake project with a library fetched as the games' are; and a state cut short."""

    def cmake(self, root):
        return subprocess.run(["cmake", "-S", str(root), "-B", str(root / "build")], stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL).returncode

    @unittest.skipUnless(shutil.which("cmake"), "no CMake")
    def test_build_is_configured_again(self):
        write(self.tmp / "lib/CMakeLists.txt", "project(lib NONE)\n")
        old, new = self.tmp / "old", self.tmp / "new"
        write(old / "tools/setup.json", json.dumps(GAME))
        write(old / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.24)\nproject(game NONE)\ninclude(FetchContent)\n"
              f'FetchContent_Declare(lib URL "{(self.tmp / "lib").as_posix()}")\nFetchContent_MakeAvailable(lib)\n')
        setup.Setup(str(old), None).forget_moved_build()  # (no build yet)
        self.assertEqual(self.cmake(old), 0)
        setup.Setup(str(old), None).forget_moved_build()  # (in its place: nothing is deleted)
        self.assertTrue((old / "build/CMakeCache.txt").exists())
        old.rename(new)
        write(new / "build/generated.cpp", "kept")
        self.assertNotEqual(self.cmake(new), 0)  # (what the player met)
        with contextlib.redirect_stdout(io.StringIO()):
            setup.Setup(str(new), None).forget_moved_build()
        self.assertEqual(self.cmake(new), 0)
        self.assertEqual((new / "build/generated.cpp").read_text(), "kept")

    def folder(self, name, inside):
        """A game set up with the image at `inside` in its folder: the setup's step for the disc, and the build's record."""
        root = self.tmp / name
        write(root / "tools/setup.json", json.dumps(GAME))
        write(root / "build/CMakeCache.txt", f"CMAKE_HOME_DIRECTORY:INTERNAL={root.as_posix()}\n")
        make_disc(root / inside)
        self.disc_step(root, "--iso", str(root / inside))
        return root

    def disc_step(self, root, *args):
        s = setup.Setup(str(root), None)
        s.args = s.arguments().parse_args(list(args))
        with contextlib.redirect_stdout(io.StringIO()):
            s.disc_step()
        self.assertEqual(s.load_state()["iso"], s.iso)
        return pathlib.Path(s.iso)

    def images(self, root):
        return sorted(p.relative_to(root).as_posix() for p in root.rglob("*.iso") if not p.is_symlink())

    def test_the_disc_in_a_folder_moved_or_copied(self):
        for place in ("assets/iso/toy-ntsc-u.iso", "my discs/toy.iso"):
            old = self.folder("old", place)
            copy, moved = self.tmp / "copy", self.tmp / "moved"
            shutil.copytree(old, copy, symlinks=True)
            self.assertEqual(self.disc_step(copy), copy / place)
            old.rename(moved)
            self.assertEqual(setup.Setup(str(moved), None).remembered_disc(), str(moved / place))  # (--check's)
            self.assertEqual(self.disc_step(moved), moved / place)
            for root in (copy, moved):
                self.assertEqual(self.images(root), [place])
                self.assertEqual(self.disc_step(root), root / place)
                shutil.rmtree(root)

    def test_the_disc_elsewhere_or_damaged(self):
        old = self.folder("old", "assets/iso/toy-ntsc-u.iso")
        place = old / "assets/iso/toy-ntsc-u.iso"
        self.assertEqual(self.disc_step(old, "--iso", str(make_disc(self.tmp / "a.iso"))), place)  # (the same image)
        self.assertEqual(self.images(old), ["assets/iso/toy-ntsc-u.iso"])
        other = make_disc(self.tmp / "b.iso", elf=b"another")
        self.assertEqual(self.disc_step(old, "--iso", str(other)), other)
        self.assertEqual(self.images(old), ["assets/iso/toy-ntsc-u-1.iso"])
        copy = self.tmp / "copy"
        shutil.copytree(old, copy, symlinks=True)
        self.assertEqual(self.disc_step(copy), other)
        if place.is_symlink():
            (copy / "assets/iso/toy-ntsc-u.iso").unlink()
        write(copy / "assets/iso/toy-ntsc-u.iso", other.read_bytes()[:-2048])  # (a copy cut short: not the one to take)
        self.assertEqual(self.disc_step(copy), other)
        make_disc(copy / "assets/iso/toy-pal.iso", boot="SCES_123.45")  # (another region's: not the disc that was set up)
        self.assertEqual(self.disc_step(copy), other)

    def test_state_cut_short(self):
        write(self.tmp / "tools/setup.json", json.dumps(GAME))
        s = setup.Setup(str(self.tmp), None)
        for text in ("", '{"iso": "/ga', "[]", "null"):
            write(self.tmp / "assets/setup-state.json", text)
            self.assertEqual(s.load_state(), {})
        s.save_state({"iso": "/game.iso"})
        self.assertEqual(s.load_state(), {"iso": "/game.iso"})


class WindowsToolsTest(Folder):
    """After an update the setup runs the new version's toolchain.ps1 itself, then starts again. Windows is made up: no PowerShell."""

    def setUp(self):
        super().setUp()
        tools = self.tmp / ".toolchain"
        self.python = tools / "msys64/clang64/bin/python.exe"
        self.stamp = tools / "toolchain-done.txt"
        write(self.python, "")
        write(self.tmp / "tools/setup.json", json.dumps(GAME))
        script = (ENGINE / "tools/rac_setup/windows/toolchain.ps1").read_bytes()
        self.current = hashlib.sha256(script).hexdigest() + "\n" + " ".join(GAME["windows_packages"]) + "\n"
        self.setup = setup.Setup(str(self.tmp), None)

    def call(self, results, python=None, env=None):
        """The commands windows_tools ran, and the exit status it ended with (None: it went on)."""
        ran = []

        def run(cmd, env=None, **_):
            ran.append((cmd, env))
            return subprocess.CompletedProcess(cmd, results[len(ran) - 1])

        def leave(code):
            raise SystemExit(code)
        with mock.patch.object(setup, "WINDOWS", True), mock.patch.object(setup.subprocess, "run", run), \
                mock.patch.object(setup.os, "_exit", leave), mock.patch.object(sys, "executable", str(python or self.python)), \
                mock.patch.object(sys, "argv", ["setup.py", "--no-play", "-j", "4"]), mock.patch.dict(os.environ, env or {}), \
                contextlib.redirect_stdout(io.StringIO()):
            try:
                self.setup.windows_tools()
            except SystemExit as e:
                return ran, e.code
            finally:
                self.assertNotIn("RAC_SETUP_TOOLS_CHECKED", os.environ)  # (not told to the game)
        return ran, None

    def test_other_tools(self):
        old_game = "A" * 64 + "\r\n"  # (the game's own script, before it was shared: the hash alone)
        for stamp in (None, old_game, self.current.replace("python", "python cmake"), "0" + self.current[1:]):
            if stamp:
                write(self.stamp, stamp)
            (tools, _), (again, env) = self.call([0, 7])[0]
            self.assertEqual((tools[0], tools[-2:]), ("powershell", ["-Root", str(self.tmp)]))
            self.assertEqual(again, [str(self.python), str(self.tmp / "tools/setup.py"), "--no-play", "-j", "4"])
            self.assertEqual(env["RAC_SETUP_TOOLS_CHECKED"], "1")
            self.assertEqual(self.call([0, 7])[1], 7)  # (the exit status of the setup started again)
        self.assertIn("could not be brought up to date", self.call([1])[1])

    def test_nothing_to_do(self):
        self.assertEqual(self.call([], env={"RAC_SETUP_TOOLS_CHECKED": "1"}), ([], None))
        self.assertEqual(self.call([], python="/usr/bin/python3"), ([], None))  # (the player's own tools)
        write(self.stamp, self.current)
        self.assertEqual(self.call([]), ([], None))


class SetupTest(Folder):
    def setUp(self):
        super().setUp()
        handler = type("H", (GitHub,), {"pages": {}})
        self.pages = handler.pages
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        at = f"http://127.0.0.1:{self.server.server_port}"
        self.env = {k: v for k, v in os.environ.items() if k not in ("GH_TOKEN", "GITHUB_TOKEN") and not k.startswith("GIT_")}
        self.env.update(RAC_SETUP_GITHUB_API=at, RAC_SETUP_ENGINE_ZIP=at + "/engine/{}.zip", no_proxy="127.0.0.1",
                        NO_PROXY="127.0.0.1", GH_CONFIG_DIR=str(self.tmp / "no-gh"), PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1",
                        GIT_CONFIG_GLOBAL=str(self.tmp / "gitconfig"), GIT_CONFIG_NOSYSTEM="1", GIT_TERMINAL_PROMPT="0")
        write(self.tmp / "gitconfig", "[user]\nname = t\nemail = t@example.invalid\n[protocol \"file\"]\nallow = always\n"
                                      "[init]\ndefaultBranch = dev\n[advice]\ndetachedHead = false\n[core]\nautocrlf = false\n")
        for v in ("1.0.0", "1.1.0"):
            self.pages[f"/engine/{v}.zip"] = zipped(engine_tree(v), f"rac-engine-{v}")
        self.game = self.tmp / "game"
        self.iso = make_disc(self.tmp / "disco è.iso")
        self.iso_bytes = self.iso.read_bytes()
        self.addCleanup(lambda: self.assertEqual(self.iso.read_bytes(), self.iso_bytes))

    # ---- helpers ----

    def unpack(self, tree, at=None):
        for name, data in tree.items():
            write((at or self.game) / name, data)
            if name.endswith(".sh"):
                os.chmod((at or self.game) / name, 0o755)

    def publish(self, tree, tag=None):
        """The version GitHub gives as a source zip: dev's, or a release's."""
        if tag:
            self.pages["/repos/RAC-Native/toy/releases/latest"] = json.dumps({"tag_name": tag}).encode()
        self.pages["/repos/RAC-Native/toy/commits/dev"] = b'{"sha": "0123456789"}'
        self.pages[f"/repos/RAC-Native/toy/zipball/{tag or 'dev'}"] = zipped(tree, "RAC-Native-toy-0123456")

    def git(self, *args, at=None):
        r = subprocess.run(["git", *args], cwd=at or self.game, env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(r.returncode, 0, r.stdout)
        return r.stdout.decode().strip()

    def run_setup(self, *args, code=0, env=None):
        r = subprocess.run([sys.executable, str(self.game / "tools" / "setup.py"), *args], cwd=self.tmp, env={**self.env, **(env or {})},
                           stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        out = r.stdout.decode("utf-8", "replace")
        self.assertEqual(r.returncode, code, out)
        return out

    def program(self):
        return (self.game / "build" / ("toy.exe" if os.name == "nt" else "toy")).read_text()

    def state(self):
        return json.loads((self.game / "assets" / "setup-state.json").read_text(encoding="utf-8"))

    def without_git(self):
        """The environment of a computer without the git program."""
        only = self.tmp / "no git"
        only.mkdir(exist_ok=True)
        return {"PATH": str(only)}

    def repositories(self, *versions):
        """The game's repository and the engine's; (a commit for each (engine, toy, more files)), dev at the first. {n: commit}"""
        engine, origin = self.tmp / "engine-origin", self.tmp / "origin"
        engine.mkdir()
        self.git("init", "-q", at=engine)
        for v in ("1.0.0", "1.1.0"):
            self.unpack(engine_tree(v), engine)
            self.git("add", "-A", at=engine)
            self.git("commit", "-qm", v, at=engine)
            self.git("tag", "v" + v, at=engine)
        origin.mkdir()
        self.git("init", "-q", at=origin)
        self.git("submodule", "add", "-q", engine.as_uri(), "engine", at=origin)
        commits = []
        for version, toy, more in versions:
            for old in self.git("ls-files", at=origin).splitlines():
                if old not in ("engine", ".gitmodules"):
                    (origin / old).unlink()
            self.unpack(game_tree(version, toy, more), origin)
            self.git("checkout", "-q", "v" + version, at=origin / "engine")
            self.git("add", "-A", at=origin)
            self.git("commit", "-qm", toy, at=origin)
            commits.append(self.git("rev-parse", "HEAD", at=origin))
        self.git("checkout", "-q", "--detach", at=origin)
        self.git("branch", "-f", "dev", commits[0], at=origin)
        self.origin, self.commits = origin, commits
        self.git("clone", "-q", "-b", "dev", origin.as_uri(), str(self.game), at=self.tmp)

    def move_dev(self, n):
        self.git("branch", "-f", "dev", self.commits[n], at=self.origin)

    # ---- a folder from GitHub's zip ----

    def test_zip_install(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        (self.game / "engine").mkdir()  # (the submodule's, empty in GitHub's zip)
        self.assertIn("engine/", self.run_setup("--check", code=10))
        self.assertEqual(list((self.game / "engine").iterdir()), [])
        out = self.run_setup("--iso", str(self.iso), "--no-play")
        for line in ("[1/3]", "[2/3]", "[3/3]"):
            self.assertIn(line, out)
        self.assertEqual(self.program(), "one\nengine 1.0.0\n")
        self.assertEqual((self.game / "assets" / "dumps" / BOOT).read_bytes(), b"\x7fELF the boot")
        self.assertEqual(self.state()["iso"], str(self.iso))
        link, path = self.game / "assets/iso/toy-ntsc-u.iso", self.game / "assets/iso/disc-path.txt"
        self.assertTrue(link.is_symlink() or path.read_text(encoding="utf-8") == f"{self.iso}\n")
        self.assertIn("up to date", self.run_setup("--check"))
        self.run_setup("--no-play")  # (the disc is remembered)

    def test_another_engine_in_the_archive(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        right = self.pages["/engine/1.0.0.zip"]
        for tree, holds in ((engine_tree("1.1.0"), "v1.1.0"), ({**engine_tree("1.0.0"), "CMakeLists.txt": b"project(x)\n"}, "no version")):
            self.pages["/engine/1.0.0.zip"] = zipped(tree, "rac-engine-x")
            out = self.run_setup("--iso", str(self.iso), "--no-play", code=1)
            self.assertIn("pins rac-engine v1.0.0", out)
            self.assertIn(holds, out)
            self.assertIn("RAC_SETUP_ENGINE_ZIP", out)
            self.assertNotIn("the release this version of the game pins", out)
            self.assertFalse((self.game / "engine").exists())
        # one unpacked by an older setup, which marked it with the version it had asked for
        self.unpack({**engine_tree("1.1.0"), ".setup-engine-commit": b"v1.0.0\n"}, self.game / "engine")
        self.assertIn("rac-engine v1.1.0, this version of the game pins v1.0.0", self.run_setup("--check", code=10))
        self.pages["/engine/1.0.0.zip"] = right
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.assertEqual(self.program(), "one\nengine 1.0.0\n")

    def test_wrong_disc(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        other = make_disc(self.tmp / "other.iso", boot="SCES_999.99")
        out = self.run_setup("--iso", str(other), "--no-play", code=1)
        self.assertIn("SCES_999.99", out)
        self.assertIn("SCUS-12345", out)
        self.assertTrue(other.is_file())
        self.assertIn("--iso", self.run_setup("--no-play", code=1))

    def test_no_one_to_ask_for_the_disc(self):
        """Windows takes NUL for a terminal: the question is asked and ends at once."""
        write(self.tmp / "tools/setup.json", json.dumps(GAME))
        s = setup.Setup(str(self.tmp), None)
        s.args = s.arguments().parse_args(["--no-play"])
        with mock.patch.object(sys, "stdin", mock.Mock(isatty=lambda: True)), contextlib.redirect_stdout(io.StringIO()), \
                mock.patch("builtins.input", side_effect=EOFError), self.assertRaises(SystemExit) as e:
            s.disc_step()
        self.assertIn("--iso", e.exception.code)

    def test_engine_not_reachable(self):
        self.unpack(game_tree("9.9.9", "one\n"))
        self.assertIn("could not be downloaded", self.run_setup("--iso", str(self.iso), code=1))

    def test_lost_console(self):
        """The window that ran the setup is closed: its output is a pipe no one reads."""
        self.unpack(game_tree("1.0.0", "one\n"))
        r, w = os.pipe()
        os.close(r)
        p = subprocess.run([sys.executable, str(self.game / "tools" / "setup.py"), "--iso", str(self.iso), "--no-play"], cwd=self.tmp,
                           env=self.env, stdin=subprocess.DEVNULL, stdout=w, stderr=w)
        os.close(w)
        self.assertEqual(p.returncode, 0)
        self.assertEqual(self.program(), "one\nengine 1.0.0\n")

    def test_zip_update(self):
        self.unpack(game_tree("1.0.0", "one\n", {"src/gone.txt": "old"}))
        self.publish(game_tree("1.0.0", "one\n", {"src/gone.txt": "old"}), "v1")
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.run_setup("--update", "--no-play")  # (records which files the archive brought)
        write(self.game / "src" / "mine.txt", "mine")
        write(self.game / "saves" / "slot", "save")
        self.publish(game_tree("1.1.0", "two\n", {"src/new.txt": "new"}), "v2")
        out = self.run_setup("--update", "--no-play")
        self.assertIn("release v2", out)
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")
        self.assertFalse((self.game / "src/gone.txt").exists())
        self.assertTrue((self.game / "src/new.txt").exists())
        self.assertEqual((self.game / "src/mine.txt").read_text(), "mine")
        self.assertEqual((self.game / "saves/slot").read_text(), "save")
        if os.name != "nt":
            self.assertTrue(os.access(self.game / "setup.sh", os.X_OK))
        self.assertIn("up to date", self.run_setup("--check"))

    def test_zip_update_fails(self):
        """The new version does not build: the sources, the engine, the program and the state are the previous ones again."""
        self.unpack(game_tree("1.0.0", "one\n", {"tools/older.py": "the old version's own"}))
        self.run_setup("--iso", str(self.iso), "--no-play")
        before = {k: v for k, v in update.zip_source_files(self.game).items()}
        state = self.state()
        self.publish(game_tree("1.1.0", "broken\n", {"src/new.txt": "new", "tools/removed-files.txt": "tools/older.py\n"}), "v2")
        out = self.run_setup("--update", "--no-play", code=1)
        self.assertIn("1 files of an older version moved", out)
        self.assertIn("putting the previous version back", out)
        self.assertEqual(update.zip_source_files(self.game), before)
        self.assertEqual(self.program(), "one\nengine 1.0.0\n")
        self.assertEqual((self.game / "engine/CMakeLists.txt").read_bytes(), engine_tree("1.0.0")["CMakeLists.txt"])
        self.assertEqual(self.state(), state)
        self.publish(game_tree("1.1.0", "two\n", {"tools/removed-files.txt": "tools/older.py\n"}), "v3")
        self.run_setup("--update", "--no-play")
        self.assertFalse((self.game / "tools/older.py").exists())
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")

    def test_zip_update_keeps_changes(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        self.publish(game_tree("1.0.0", "one\n"), "v1")
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.run_setup("--update", "--no-play")
        write(self.game / "src/toy.txt", "my own\n")
        self.publish(game_tree("1.0.0", "two\n"), "v2")
        self.assertIn("src/toy.txt", self.run_setup("--update", "--no-play", code=1))
        self.assertEqual((self.game / "src/toy.txt").read_text(), "my own\n")

    def test_no_release_yet(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.publish(game_tree("1.0.0", "two\n"))
        self.assertIn("no release yet", self.run_setup("--update", "--no-play"))
        self.assertEqual(self.program(), "two\nengine 1.0.0\n")

    def test_offline(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.run_setup("--update", "--no-play", code=1, env={"RAC_SETUP_GITHUB_API": "http://127.0.0.1:9"})
        self.assertEqual(self.program(), "one\nengine 1.0.0\n")
        self.assertIn("up to date", self.run_setup("--check"))

    # ---- a git clone ----

    @unittest.skipUnless(GIT, "no git")
    def test_git(self):
        """Install, update, an update that fails, a version that builds again."""
        self.repositories(("1.0.0", "one\n", {}), ("1.1.0", "two\n", {}), ("1.0.0", "broken\n", {}), ("1.0.0", "four\n", {}))
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.assertEqual(self.program(), "one\nengine 1.0.0\n")
        self.move_dev(1)
        self.run_setup("--update", "--channel", "development", "--no-play")
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")
        self.move_dev(2)
        self.run_setup("--update", "--no-play", code=1)
        self.assertEqual(self.git("rev-parse", "HEAD"), self.commits[1])
        self.assertEqual(self.git("status", "--porcelain"), "")
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")
        self.move_dev(3)
        self.run_setup("--update", "--no-play")
        self.assertEqual(self.program(), "four\nengine 1.0.0\n")
        write(self.game / "src/toy.txt", "my own\n")
        self.assertIn("local changes", self.run_setup("--update", "--no-play", code=1))
        self.assertEqual((self.game / "src/toy.txt").read_text(), "my own\n")

    @unittest.skipUnless(GIT, "no git")
    def test_git_commits_on_a_dev_not_checked_out(self):
        self.repositories(("1.0.0", "one\n", {}), ("1.1.0", "two\n", {}))
        self.run_setup("--iso", str(self.iso), "--no-play")
        write(self.game / "src/toy.txt", "my own\n")
        self.git("-c", "user.name=t", "-c", "user.email=t@example.invalid", "commit", "-q", "-a", "-m", "mine")
        mine = self.git("rev-parse", "dev")
        self.git("checkout", "-q", "--detach", self.commits[0])
        self.move_dev(1)
        self.assertIn("local commits", self.run_setup("--update", "--channel", "development", "--no-play", code=1))
        self.assertEqual((self.git("rev-parse", "dev"), self.git("rev-parse", "HEAD")), (mine, self.commits[0]))
        self.git("branch", "-f", "dev", self.commits[0])
        self.run_setup("--update", "--no-play")
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")

    @unittest.skipUnless(GIT, "no git")
    def test_git_release(self):
        self.repositories(("1.0.0", "one\n", {}), ("1.1.0", "two\n", {}))
        self.git("tag", "v0.2.0", self.commits[1], at=self.origin)
        self.publish({}, "v0.2.0")
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.run_setup("--update", "--no-play")
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")
        self.assertIn("Already at release", self.run_setup("--update", "--no-play"))

    @unittest.skipUnless(GIT and os.name != "nt", "no git, or one that Python finds anyway")
    def test_clone_without_git(self):
        """A clone on a computer that has lost git is updated from the source zip; with git again, and the clone put back in step,
        git takes over."""
        self.repositories(("1.0.0", "one\n", {"src/gone.txt": "old"}), ("1.1.0", "two\n", {}))
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.publish(game_tree("1.1.0", "broken\n"), "v2")
        self.run_setup("--update", "--no-play", env=self.without_git(), code=1)
        self.assertEqual(self.program(), "one\nengine 1.0.0\n")
        self.publish(game_tree("1.1.0", "two\n"), "v2")
        self.run_setup("--update", "--no-play", env=self.without_git())
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")
        self.assertFalse((self.game / "src/gone.txt").exists())
        self.assertIn("up to date", self.run_setup("--check"))
        self.run_setup("--no-play")  # (git is back, but its commit is the old version's: the engine stays the new one's)
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")
        self.move_dev(1)
        self.git("fetch", "-q")
        self.git("reset", "-q", "--hard", "origin/dev")
        self.run_setup("--update", "--channel", "development", "--no-play")
        self.assertEqual(self.program(), "two\nengine 1.1.0\n")
        self.assertNotIn("zip_over_git", self.state())
        self.assertEqual(self.git("status", "--porcelain"), "")
        self.assertIn("up to date", self.run_setup("--check"))

    # ---- the scripts before Python ----

    def test_game_files(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        tool = [sys.executable, str(ENGINE / "tools/rac_setup/game_files.py")]
        run = lambda what: subprocess.run([*tool, what, str(self.game)], stdout=subprocess.PIPE)
        self.assertEqual(run("check").returncode, 0)
        write(self.game / "setup.sh", "changed")
        r = run("check")
        self.assertEqual((r.returncode, b"setup.sh" in r.stdout), (1, True))
        run("copy")
        self.assertEqual(run("check").returncode, 0)

    @unittest.skipUnless(BASH, "no bash of this system (on Windows: Git's or MSYS2's, not WSL's)")
    def test_setup_sh(self):
        self.unpack(game_tree("1.0.0", "one\n"))
        if subprocess.run([BASH, "-c", "python3 -c ''"], env=self.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
            self.skipTest(f"no python3 for {BASH}, which setup.sh needs")  # (Windows' own Python is python.exe: setup.cmd is for it)
        # (with /: setup.sh finds its folder by it, and a path of Windows' has none)
        r = subprocess.run([BASH, (self.game / "setup.sh").as_posix(), "--check"], env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(r.returncode, 10, r.stdout)

    @unittest.skipUnless(POWERSHELL, "no PowerShell")
    def test_powershell(self):
        """The engine fetched by tools/windows/engine.ps1, and every script free of syntax errors and of letters PowerShell 5 misreads."""
        self.unpack(game_tree("1.0.0", "one\n"))
        for script in (ENGINE / "tools/rac_setup").rglob("*.ps1"):
            script.read_bytes().decode("ascii")
            parse = ("$e = $null; [void][Management.Automation.Language.Parser]::ParseFile($env:SCRIPT, [ref]$null, [ref]$e); "
                     "$e | ForEach-Object { \"$_\" }; exit $e.Count")
            r = subprocess.run([POWERSHELL, "-NoProfile", "-Command", parse], env={**self.env, "SCRIPT": str(script)},
                               stdout=subprocess.PIPE)
            self.assertEqual(r.returncode, 0, r.stdout)
        script = self.game / "tools" / "windows" / "engine.ps1"
        right, self.pages["/engine/1.0.0.zip"] = self.pages["/engine/1.0.0.zip"], self.pages["/engine/1.1.0.zip"]
        r = subprocess.run([POWERSHELL, "-NoProfile", "-File", str(script)], env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(r.returncode, 1, r.stdout)
        for text in (b"pins rac-engine v1.0.0", b"holds v1.1.0", b"RAC_SETUP_ENGINE_ZIP"):
            self.assertIn(text, r.stdout.replace(b"\r\n", b"").replace(b"\n", b""))
        self.assertFalse((self.game / "engine").exists())
        self.pages["/engine/1.0.0.zip"] = right
        for _ in range(2):
            r = subprocess.run([POWERSHELL, "-NoProfile", "-File", str(script)], env=self.env, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
            self.assertEqual(r.returncode, 0, r.stdout)
        self.assertEqual((self.game / "engine/.setup-engine-commit").read_text().strip(), "v1.0.0")
        self.run_setup("--iso", str(self.iso), "--no-play")
        self.assertFalse((self.game / "build" / "engine-previous").exists())


if __name__ == "__main__":
    unittest.main()
