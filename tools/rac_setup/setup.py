"""The setup every game runs (docs/setup.md). The game's tools/setup.py makes a class of its own from Setup, with its steps."""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time

from . import disc, system, win_dlls
from .console import ask, say, step, tolerate_lost_console, warn
from .update import Updater

HERE = os.path.dirname(os.path.abspath(__file__))
WINDOWS = os.name == "nt"

USAGE = """{title} ({project}): checks your disc image, translates the game's code from it and builds the game.

    {cmd} --iso <path-to-your-iso>     the first time (the disc is remembered)
    {cmd}                              again after an update of the sources: only what changed is redone
    {cmd} --update [--channel stable|development]
                                       the newest release (stable) or the newest changes (development), set up; the channel is
                                       remembered. Changes of yours are never overwritten, and when anything fails the
                                       previous version is put back
    {cmd} --check                      what a setup would redo now, one line each: exit 10 when something is due, 0 when not

Everything is written in assets/ (never committed) and build/. The disc image is only read, never moved, changed or deleted."""


class Setup:
    """What a game changes: `steps`, `extra_due`, setup.json (docs/setup.md, "A game's setup.json"), and options of its own
    (`arguments`, `update_arguments`, `work`)."""

    def __init__(self, root, engine_fetch):
        tolerate_lost_console()
        self.root = os.path.abspath(root)
        self.engine_fetch = engine_fetch  # (the game's tools/engine_fetch.py)
        with open(os.path.join(root, "tools", "setup.json"), encoding="utf-8") as f:
            self.game = json.load(f)
        self.assets = os.path.join(self.root, "assets")
        self.dumps = os.path.join(self.assets, "dumps")
        self.build = os.path.join(self.root, "build")
        self.state_file = os.path.join(self.assets, "setup-state.json")
        self.built_file = os.path.join(self.build, ".setup-built")
        self.iso = None  # (from the disc's step on)
        self.args = None
        self.moved = []  # (move_removed_files)

    # ---- for the game's steps ----

    def program(self, name):
        """A program of the build's."""
        return os.path.join(self.build, name + (".exe" if WINDOWS else ""))

    def run(self, *cmd):
        """A command from the game's folder; the setup stops when it fails (its own words are above)."""
        r = subprocess.run([str(c) for c in cmd], cwd=self.root)
        if r.returncode:
            name = os.path.basename(str(cmd[1] if cmd[0] == sys.executable else cmd[0]))
            sys.exit(f"[setup] {name} stopped with exit code {r.returncode}: the reason is above. The next run of the setup "
                     "goes on from here.")

    def attempt(self, without, *cmd):
        """A command the game can start without: when it fails, `without` is said and the setup goes on."""
        if subprocess.run([str(c) for c in cmd], cwd=self.root).returncode:
            warn(without)

    def python(self, script, *args):
        self.run(sys.executable, os.path.join(self.root, *script.split("/")), *args)

    def configure(self, *definitions):
        self.forget_moved_build()
        cmd = ["cmake", "-S", ".", "-B", "build"]
        if not os.path.isfile(os.path.join(self.build, "CMakeCache.txt")):
            cmd.append("-DCMAKE_BUILD_TYPE=" + self.game.get("build_type", "Release"))
        self.run(*cmd, *definitions)

    def compile(self, *targets):
        """The targets, or everything."""
        started = time.time()
        self.run("cmake", "--build", "build", "-j", self.build_jobs, *(["--target", *targets] if targets else []))
        if not targets:  # (for `due`: a source newer than the program may change nothing in it, and is not due for ever)
            with open(self.built_file, "w", encoding="ascii") as f:
                f.write("the time of this file: when the setup's last whole build began\n")
            os.utime(self.built_file, (started, started))

    def bundle_dlls(self):
        """Windows: the DLLs the game needs, beside it, so that it starts without the toolchain's folder in PATH."""
        if not WINDOWS:
            return
        with open(os.path.join(self.build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
            compiler = next((l.split("=", 1)[1].strip() for l in f if l.startswith("CMAKE_CXX_COMPILER:")), "")
        copied, lost = win_dlls.bundle(self.program(self.game["exe"]), [os.path.dirname(compiler)] if compiler else [])
        if copied:
            say(f"{len(copied)} DLLs copied beside the game")
        if lost:
            sys.exit(f"[setup] the game is built, but it needs DLLs that were not found: {', '.join(lost)}. Install them in the "
                     "toolchain and run the setup again.")

    def generated_current(self):
        """Whether assets/generated/src is whole and made by these generators (the fingerprint CMake checks too)."""
        out = os.path.join(self.assets, "generated")
        try:
            with open(os.path.join(out, "src", "generated_sources.cmake"), encoding="utf-8") as f:
                made = f.read()
        except OSError:
            return False
        ask_generators = [sys.executable, os.path.join(self.root, "tools", "codegen", "generate_all.py")]
        now, files = (subprocess.run(ask_generators + [a], capture_output=True, text=True, check=True, cwd=self.root).stdout
                      for a in ("--code-inputs", "--files"))
        name = self.game["codegen_fingerprint"]
        return f'{name} "{now.split(chr(10), 1)[0].strip()}"' in made and all(
            os.path.isfile(os.path.join(out, f)) for f in files.split())

    def generate(self):
        """The game's code, written from the disc's by tools/codegen/generate_all.py, when it is not there or not current."""
        if not self.args.force and self.generated_current():
            say("the game's code: already generated, up to date (--force makes it again)")
            return
        say("generating the code from the game's own (once for each version: from half an hour to a few hours)")
        cache = self.game.get("generated_cache")
        if cache:  # (the units already generated, kept so that an update makes only those that change: in the game's folder)
            os.environ.setdefault(cache, os.path.join(self.assets, "generated-units"))
        self.python("tools/codegen/generate_all.py", "--out", os.path.join(self.assets, "generated"), "--no-insn-comments",
                    "--jobs", self.gen_jobs, *(["--no-cache"] if cache and self.args.force else []))

    # ---- what a game says ----

    def steps(self):
        """[(title, a function)]: what follows the engine and the disc."""
        raise NotImplementedError

    def extra_due(self):
        """More lines for --check: what of the game's own is missing."""
        return []

    def update_arguments(self):
        """The options of the game's own that --update hands to the new version's setup."""
        return []

    # ---- the state ----

    def load_state(self):
        try:
            with open(self.state_file, encoding="utf-8") as f:
                state = json.load(f)
        except (OSError, ValueError):  # (none yet, or cut short by a full disk)
            return {}
        return state if isinstance(state, dict) else {}

    def save_state(self, state):
        os.makedirs(self.assets, exist_ok=True)
        with open(self.state_file + ".new", "w", encoding="utf-8") as f:
            json.dump(state, f, indent=2)
            f.write("\n")
        os.replace(self.state_file + ".new", self.state_file)

    def due(self):
        """What a setup would redo now ([]: nothing), without doing it."""
        out = []
        engine_ok, line = self.engine_fetch.check(self.root)
        if not engine_ok:
            out.append(line)
        exe = self.program(self.game["exe"])
        built = os.path.isfile(exe)
        if not built:
            out.append("the game is not built yet")
        iso = self.remembered_disc()
        if not iso or not os.path.isfile(iso):
            out.append("the disc image is not set up, or is no longer where it was")
        if engine_ok:
            try:
                current = self.generated_current()
            except (OSError, subprocess.CalledProcessError):
                current = False
            if not current:
                out.append("the game's code, generated from the disc")
        if built and self._newest(self.game["build_inputs"]) > self._newest(["build/.setup-built"]) and \
                self._newest(self.game["build_inputs"]) > os.path.getmtime(exe):
            out.append("the game's program (its sources are newer)")
        return out + self.extra_due()

    def _newest(self, tops):
        newest = 0.0
        for top in tops:
            top = os.path.join(self.root, *top.split("/"))
            if os.path.isfile(top):
                newest = max(newest, os.path.getmtime(top))
            for d, dirs, files in os.walk(top):
                dirs[:] = [x for x in dirs if x not in (".git", "__pycache__")]
                for f in files:
                    try:
                        newest = max(newest, os.path.getmtime(os.path.join(d, f)))
                    except OSError:
                        pass
        return newest

    def _build_home(self):
        """The folder build/ was configured in, "" when it was not."""
        try:
            with open(os.path.join(self.build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
                return next((l.split("=", 1)[1].strip() for l in f if l.startswith("CMAKE_HOME_DIRECTORY:")), "")
        except OSError:
            return ""

    def forget_moved_build(self):
        """After the game's folder was moved, renamed or copied, build/ still names the old place and CMake refuses it: its
        configuration deleted, the next one makes it again (the libraries' downloads stay)."""
        cache, home = os.path.join(self.build, "CMakeCache.txt"), self._build_home()
        try:
            if not home or os.path.samefile(home, self.root):
                return
        except OSError:  # (the old place is gone)
            pass
        say(f"the game's folder was moved (it was {home}): the build is configured again")
        os.remove(cache)
        shutil.rmtree(os.path.join(self.build, "CMakeFiles"), ignore_errors=True)
        deps = os.path.join(self.build, "_deps")
        for d in os.listdir(deps) if os.path.isdir(deps) else []:
            if d.endswith(("-subbuild", "-build")):
                shutil.rmtree(os.path.join(deps, d), ignore_errors=True)

    def move_removed_files(self):
        """In a folder without git: the files of an older version that a source zip unpacked over it leaves behind
        (tools/removed-files.txt, when the game has one) moved to build/removed-files/. A setup that fails puts them back: an
        update then returns to that older version, which may need them (its updater does not know they went)."""
        try:
            with open(os.path.join(self.root, "tools", "removed-files.txt"), encoding="utf-8") as f:
                paths = [l.strip() for l in f if l.strip() and not l.startswith("#")]
        except OSError:
            return
        if self.engine_fetch.git_problem(self.root) is None:
            return
        for rel in paths:
            src = os.path.join(self.root, *rel.split("/"))
            if os.path.isfile(src):
                dst = os.path.join(self.build, "removed-files", *rel.split("/"))
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                os.replace(src, dst)
                self.moved.append((src, dst))
        if self.moved:
            say(f"{len(self.moved)} files of an older version moved to build/removed-files/")

    def put_moved_files_back(self):
        for src, dst in self.moved:
            if os.path.isfile(dst) and not os.path.lexists(src):
                os.makedirs(os.path.dirname(src), exist_ok=True)
                os.replace(dst, src)
        self.moved = []

    def windows_tools(self):
        """Windows, with setup.cmd's own tools (.toolchain): the script that installs them run again when it, or the packages the
        game asks for, are not those that were installed: setup.cmd ran the script of the version before an update. Then the
        setup starts again, as the packages may have replaced Python."""
        tools, script = os.path.join(self.root, ".toolchain"), os.path.join(HERE, "windows", "toolchain.ps1")
        checked = os.environ.pop("RAC_SETUP_TOOLS_CHECKED", None)  # (this run is the one started again, below)
        here = os.path.normcase(os.path.realpath(sys.executable))
        if not WINDOWS or checked or not here.startswith(os.path.normcase(os.path.realpath(tools)) + os.sep):
            return
        try:
            with open(os.path.join(tools, "toolchain-done.txt"), encoding="ascii", errors="replace") as f:
                done = f.read().split("\n")
        except OSError:
            done = []
        with open(script, "rb") as f:
            if done[:2] == [hashlib.sha256(f.read()).hexdigest(), " ".join(self.game["windows_packages"])]:
                return
        say("checking the tools that build the game (this version may need new ones)...")
        r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, "-Root", self.root])
        if r.returncode:
            sys.exit("[setup] the tools that build the game could not be brought up to date (see above). Run setup.cmd again.")
        again = subprocess.run([sys.executable, os.path.join(self.root, "tools", "setup.py"), *sys.argv[1:]],
                               env=dict(os.environ, RAC_SETUP_TOOLS_CHECKED="1"))
        sys.stdout.flush()
        os._exit(again.returncode)  # (at once: this Python's own files may be another version's by now)

    # ---- the disc ----

    def moved_here(self, path):
        """A path remembered from before the game's folder was moved or copied: where that file is now, when it was inside."""
        home = self._build_home()
        if not path or not home:
            return path
        try:
            inside = os.path.relpath(os.path.normcase(path), os.path.normcase(home))
        except ValueError:  # (Windows: another drive)
            return path
        if inside.split(os.sep)[0] == os.pardir:
            return path
        here = os.path.join(self.root, os.path.relpath(path, home))
        return here if os.path.isfile(here) and not os.path.islink(here) else path

    def remembered_disc(self):
        """The disc image of the last setup, or None. One in assets/iso/, where the game looks for it, is taken before the path that
        was remembered: in a folder that was copied, that path is the first folder's."""
        state = self.load_state()
        iso = self.moved_here(state.get("iso"))
        there = bool(iso) and os.path.isfile(iso)
        for boot, known in self.game["discs"].items():
            place = os.path.join(self.assets, "iso", known["link"])
            if there and boot != state.get("boot_elf"):  # (another region's: not the disc that was set up)
                continue
            if os.path.isfile(place) and not os.path.islink(place) and disc.whole(place) == boot:
                return place
        return iso

    def disc_step(self):
        """The disc image checked and remembered, its link (or its path) where the game looks for it, its boot ELF extracted."""
        for d in (os.path.join(self.assets, "iso"), self.dumps):
            os.makedirs(d, exist_ok=True)
        state = self.load_state()
        iso = self.args.iso or self.remembered_disc()
        if not iso and sys.stdin is not None and sys.stdin.isatty():  # (setup.cmd double-clicked)
            try:
                iso = input("Your disc image (drag the .iso file here, then Enter): ").strip().strip('"\'')
            except (EOFError, KeyboardInterrupt):  # (no one there after all: Windows takes NUL, the launcher's, for a terminal)
                print()
        if not iso:
            sys.exit(f"Give your disc image the first time: {system.SETUP_CMD} --iso <path-to-your-iso>")
        iso = os.path.abspath(iso)
        if not os.path.isfile(iso):
            sys.exit(f"Disc image not found: {iso}")
        try:
            boot, files = disc.boot_elf(iso)
            known = self.game["discs"].get(boot)
            if known is None:
                wanted = " or ".join(f"{d['serial']}, {d['region']}" for d in self.game["discs"].values())
                sys.exit(f"{iso}: this disc cannot be used (it starts {boot}). {self.game['title']} needs {wanted}.")
            elf = disc.read_file(iso, *files[boot])
        except (OSError, ValueError) as e:
            sys.exit(f"{iso}: {e}")
        say(f"disc: {known['serial']}, {known['region']} ({iso})")
        at = os.path.join(self.assets, "iso")
        for other in self.game["discs"].values():  # (the game opens the first link it finds)
            if other is not known and os.path.islink(os.path.join(at, other["link"])):
                os.remove(os.path.join(at, other["link"]))
        path_file, place = os.path.join(at, "disc-path.txt"), os.path.join(at, known["link"])
        if disc.link(iso, place):
            if not os.path.islink(place):  # (an image in the game's folder: that one is remembered)
                iso = place
            if os.path.exists(path_file):
                os.remove(path_file)
        else:
            with open(path_file, "w", encoding="utf-8") as f:  # (the game reads it as UTF-8, on Windows too)
                f.write(iso + "\n")
        with open(os.path.join(self.dumps, boot), "wb") as f:
            f.write(elf)
        say(f"boot ELF: assets/dumps/{boot} ({len(elf)} bytes)")
        self.iso, self.boot = iso, boot
        state.update({"iso": iso, "boot_elf": boot})
        self.save_state(state)

    # ---- the run ----

    def play(self):
        return subprocess.run([self.program(self.game["exe"]), *self.game.get("run_args", [])], cwd=self.root).returncode

    def arguments(self):
        ap = argparse.ArgumentParser(allow_abbrev=False, formatter_class=argparse.RawDescriptionHelpFormatter, description=USAGE.format(
            title=self.game["title"], project=self.game["project"], cmd=system.SETUP_CMD), usage=argparse.SUPPRESS)
        ap.add_argument("--iso", help="your disc image")
        ap.add_argument("-j", type=int, help="jobs at once (default: by the CPU's cores and the memory)")
        ap.add_argument("--force", action="store_true", help="generate the game's code again even when it is up to date")
        ap.add_argument("--update", action="store_true", help="update the sources first")
        ap.add_argument("--channel", choices=("stable", "development"), help="with --update: the channel, remembered")
        ap.add_argument("--check", action="store_true", help="only say what a setup would redo")
        ap.add_argument("--play", action="store_true", help="start the game at the end, without asking")
        ap.add_argument("--no-play", action="store_true", help="do not ask to start the game (the launcher's)")
        return ap

    def main(self, argv=None):
        os.environ["PYTHONUTF8"] = "1"  # (Windows: the generators read the sources in UTF-8, not in the system's code page)
        self.args = a = self.arguments().parse_args(argv)
        if a.j is not None and a.j < 1:
            sys.exit("-j needs a number of jobs, 1 or more")
        if a.check:
            due = self.due()
            print("\n".join(due) if due else "up to date")
            return 10 if due else 0
        if a.update:
            return Updater(self).run()
        done = False
        try:
            code = self.work()
            done = True
            return code
        finally:
            if not done:
                self.put_moved_files_back()

    def engine_step(self, total, builds=True):
        """The first step. `builds`: the run compiles something, so what a build needs is looked for."""
        step(1, total, "The engine and the tools")
        self.windows_tools()  # (it may start this setup again: before anything is moved)
        self.move_removed_files()
        say(self.engine_fetch.check(self.root)[1])  # (tools/setup.py brought it up to date: engine_fetch.before_setup)
        pin = os.path.join(self.root, "tools", "check_engine_pin.py")
        if self.engine_fetch.git_problem(self.root) is None and os.path.isfile(pin):  # (for who works on the game: said only)
            r = subprocess.run([sys.executable, pin], cwd=self.root, capture_output=True, text=True)
            if r.returncode == 1:
                warn(r.stderr.strip())
        a = self.args
        self.gen_jobs = a.j or system.auto_jobs(self.game.get("gen_gb_per_job", 2.0))
        self.build_jobs = a.j or system.auto_jobs(self.game.get("build_gb_per_job", 3.0))
        if not builds:
            return
        system.check_system(self.game, self.root)
        if a.j is None:
            say(f"jobs at once: {self.gen_jobs} for the code's generation, {self.build_jobs} for the build (-j N to choose)")

    def work(self):
        """A setup, from the engine to the game."""
        a, steps = self.args, self.steps()
        total = 2 + len(steps)
        self.engine_step(total)
        step(2, total, "Your disc image")
        self.disc_step()
        for n, (title, work) in enumerate(steps, 3):
            step(n, total, title)
            work()
        play = "play.cmd" if WINDOWS else "play.sh"
        if not os.path.isfile(os.path.join(self.root, play)):
            play = os.path.relpath(self.program(self.game["exe"]), self.root)
        say(f"done: {play if WINDOWS else './' + play} starts the game")
        if a.play or (not a.no_play and ask("Start the game now?", False)):
            return self.play()
        return 0
