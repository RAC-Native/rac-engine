"""--update: the new sources with git (a clone) or GitHub's source zip (a download without git, or a clone git cannot update), then
the setup of them in a child process; when that fails, the previous sources, engine and program are put back.

The channel: stable, the newest release tag (v*), or development, the dev branch (stable without any release yet: dev). A player's
local changes are never overwritten without a yes; the saves live outside the game's folder."""
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

from .console import ask, color, fail, ok, step, warn
from .system import SETUP_CMD, WINDOWS

DEV_BRANCH = "dev"
# (what the source zip never touches: the clone, the setup's own MSYS2, what is made from the player's disc, and engine/, which
# the setup brings to the pinned release itself)
ZIP_PROTECTED = {".git", ".toolchain", "assets", "build", "engine", "scratch", "saves"}


def github_token():
    """A GitHub token for the API (only tried after an anonymous request was refused: a fork kept private, or the rate
    limit): GH_TOKEN / GITHUB_TOKEN, else the GitHub CLI's login; None without one."""
    for name in ("GH_TOKEN", "GITHUB_TOKEN"):
        if os.environ.get(name):
            return os.environ[name]
    if shutil.which("gh"):
        try:
            r = subprocess.run(["gh", "auth", "token"], capture_output=True, text=True, timeout=10)
            if r.returncode == 0 and r.stdout.strip():
                return r.stdout.strip()
        except (OSError, subprocess.SubprocessError):
            pass
    return None


def zip_source_files(root):
    out = {}
    for p in root.rglob("*"):
        if not p.is_file():
            continue
        rel = p.relative_to(root)
        if rel.parts[0] in ZIP_PROTECTED or "__pycache__" in rel.parts:
            continue
        out[rel.as_posix()] = hashlib.sha256(p.read_bytes()).hexdigest()
    return out


def git_index_paths(root):
    """The files a git clone tracks, read from .git/index without git (index versions 2 to 4): {path: (mtime in seconds,
    size)} as git last saw them on disk; None when it cannot be read. (The source zip unpacked over a clone without git
    removes, as a checkout would, the tracked files the new version no longer has, and asks first when a tracked file
    looks edited since: another size or time than git recorded.)"""
    try:
        data = (root / ".git" / "index").read_bytes()
        if data[:4] != b"DIRC":
            return None
        version, count = struct.unpack(">II", data[4:12])
        if version not in (2, 3, 4):
            return None
        pos, prev, out = 12, b"", {}
        for _ in range(count):
            mtime, size = struct.unpack(">I", data[pos + 8:pos + 12])[0], struct.unpack(">I", data[pos + 36:pos + 40])[0]
            flags = struct.unpack(">H", data[pos + 60:pos + 62])[0]
            submodule = struct.unpack(">I", data[pos + 24:pos + 28])[0] == 0o160000  # (engine/: no file, and not the zip's to change)
            start = pos + 62 + (2 if version >= 3 and flags & 0x4000 else 0)
            if version == 4:  # (the path: how many bytes of the previous one to drop, then the rest)
                c = data[start]
                start += 1
                drop = c & 127
                while c & 128:
                    c = data[start]
                    start += 1
                    drop = ((drop + 1) << 7) | (c & 127)
                end = data.index(b"\0", start)
                path = prev[:len(prev) - drop] + data[start:end]
                pos = end + 1
            else:
                end = data.index(b"\0", start)
                path = data[start:end]
                pos += ((end - pos) + 8) & ~7
            prev = path
            if (flags >> 12) & 3 == 0 and not submodule:
                out[path.decode("utf-8")] = (mtime, size)
        return out
    except (OSError, ValueError, IndexError, struct.error, UnicodeDecodeError):
        return None


def file_sha256(path):
    try:
        return hashlib.sha256(path.read_bytes()).hexdigest()
    except OSError:
        return None


class Updater:
    def __init__(self, setup):
        self.setup = setup
        self.root = Path(setup.root)
        self.build = Path(setup.build)
        self.exe = Path(setup.program(setup.game["exe"]))
        self.state_file = Path(setup.state_file)
        # (RAC_SETUP_GITHUB_API: another address, the tests')
        self.api = (os.environ.get("RAC_SETUP_GITHUB_API") or "https://api.github.com") + "/repos/" + setup.game["repo"]

    def github_request(self, path, timeout):
        import urllib.request
        headers = {"Accept": "application/vnd.github+json", "User-Agent": "rac-native-setup",
                   "X-GitHub-Api-Version": "2022-11-28"}
        import urllib.error
        try:  # (anonymous first: the repositories are public, and a stale token would be refused where no token is not)
            return urllib.request.urlopen(urllib.request.Request(self.api + path, headers=headers), timeout=timeout)
        except urllib.error.HTTPError as e:
            token = github_token()
            if e.code not in (401, 403, 404) or not token:
                raise
            headers["Authorization"] = f"Bearer {token}"
            return urllib.request.urlopen(urllib.request.Request(self.api + path, headers=headers), timeout=timeout)

    def github_get_json(self, path):
        with self.github_request(path, 15) as r:
            return json.load(r)

    def latest_release_tag(self):
        """The latest release's tag from GitHub (or from the fetched git tags when offline / rate-limited); None when there
        is no release yet."""
        lookup_error = None
        try:
            tag = str(self.github_get_json("/releases/latest").get("tag_name") or "").strip()
            if tag:
                return tag
        except Exception as e:  # (404: no release yet; anything else, the check failed: the git tags, else an error)
            if getattr(e, "code", None) != 404:
                lookup_error = e
        if self.git_problem() is None:
            subprocess.run(["git", "fetch", "--tags", "origin"], cwd=self.root, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            out = subprocess.run(["git", "tag", "-l", "v*"], cwd=self.root, capture_output=True, text=True).stdout.splitlines()
            tags = []
            for t in out:
                m = re.match(r"^v(\d+)\.(\d+)\.(\d+)$", t.strip())
                if m:
                    tags.append(((int(m.group(1)), int(m.group(2)), int(m.group(3))), t.strip()))
            if tags:
                return max(tags)[1]
        if lookup_error is not None:
            fail(f"Could not find the latest release on GitHub ({lookup_error}). Your current build was not changed; "
                 "try the update again later.")
        return None

    def update_channel(self, override):
        """The update channel: --channel when given (and kept for the next updates), else the last one used; stable by
        default. Stable without any release yet: dev, with a note."""
        state = self.setup.load_state()
        channel = override or state.get("update_channel") or "stable"
        if override and state.get("update_channel") != override:
            state["update_channel"] = override
            self.setup.save_state(state)
        tag = None
        if channel == "stable":
            tag = self.latest_release_tag()
            if tag is None:
                warn("There is no release yet: updating to the latest commits on dev (the development channel).")
                channel = "development"
        return channel, tag

    def wait_for_exe(self):
        """On Windows, waits briefly for the game to finish exiting before touching its program."""
        if not WINDOWS or not self.exe.exists():
            return
        import time
        for _ in range(50):
            try:
                with open(self.exe, "ab"):
                    return
            except OSError:
                time.sleep(0.1)

    def git_problem(self):
        """Why this folder cannot be updated with git (None: it can): no .git, no 'git' program (a clone on Windows without
        Git installed), or a git that cannot read the clone (for example "dubious ownership")."""
        if not (self.root / ".git").exists():
            return "this folder is not a git clone"
        if not shutil.which("git"):
            return "'git' is not installed"
        try:
            r = subprocess.run(["git", "rev-parse", "--verify", "-q", "HEAD"], cwd=self.root, capture_output=True, text=True)
        except OSError as e:
            return f"'git' could not be run ({e})"
        if r.returncode != 0 or not r.stdout.strip():
            why = (r.stderr.strip().splitlines() or ["no commit checked out"])[0]
            return f"git cannot read this clone ({why})"
        return None

    def git_out(self, *cmd):
        return subprocess.run(["git", *cmd], cwd=self.root, capture_output=True, text=True).stdout.strip()

    def update_git(self, channel, tag):
        """Updates a git clone (`git fetch`, then checks out the release tag or fast-forwards dev). Returns a restore
        callback, or None when nothing was changed (another branch)."""
        if self.git_out("status", "--porcelain", "--untracked-files=no"):
            fail("Your source files have local changes (git status). They are never overwritten: commit or stash them first.")
        branch = self.git_out("rev-parse", "--abbrev-ref", "HEAD")
        old_head = self.git_out("rev-parse", "HEAD")
        if branch not in (DEV_BRANCH, "main", "HEAD"):
            warn(f"This clone is on branch '{branch}' (not {DEV_BRANCH}): leaving the branch as it is.")
            return None
        restore_ref = branch if branch != "HEAD" else old_head

        def restore():
            subprocess.run(["git", "checkout", "-q", restore_ref], cwd=self.root, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if branch != "HEAD" and old_head:
                subprocess.run(["git", "reset", "--hard", "-q", old_head], cwd=self.root,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            # (engine/ back too: left at the new version's commit, git shows it as a local change and the next update refuses)
            subprocess.run(["git", "submodule", "update", "--init", "--recursive"], cwd=self.root,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        if channel == "stable":
            print(f"  Fetching release {tag}...", flush=True)
            if subprocess.run(["git", "fetch", "--tags", "origin"], cwd=self.root).returncode != 0:
                fail("git fetch failed (check your internet connection). Your current build was not changed.")
            target = self.git_out("rev-parse", f"{tag}^{{commit}}")
            if not target:
                fail(f"Release tag {tag} was not found in the repository. Your current build was not changed.")
            if target == old_head and branch == "HEAD":
                ok(f"Already at release {tag}.")
                return restore
            if subprocess.run(["git", "checkout", "-q", tag], cwd=self.root).returncode != 0:
                restore()
                fail(f"Could not check out {tag}. Your current build was not changed.")
            ok(f"Checked out release {tag}.")
            return restore

        print(f"  Fetching {DEV_BRANCH} from origin...", flush=True)
        if subprocess.run(["git", "fetch", "origin", DEV_BRANCH], cwd=self.root).returncode != 0:
            fail(f"git fetch origin {DEV_BRANCH} failed (check your internet connection). Your current build was not changed.")
        # (what is checked out, and a local dev branch that is not: the checkout below moves it)
        for commit in dict.fromkeys(filter(None, (old_head, self.git_out("rev-parse", "-q", "--verify", f"refs/heads/{DEV_BRANCH}")))):
            if subprocess.run(["git", "merge-base", "--is-ancestor", commit, f"origin/{DEV_BRANCH}"], cwd=self.root).returncode != 0:
                fail(f"This clone has local commits not on origin/{DEV_BRANCH}. They are never overwritten.")
        new_head = self.git_out("rev-parse", f"origin/{DEV_BRANCH}")
        if branch != DEV_BRANCH:
            if subprocess.run(["git", "checkout", "-B", DEV_BRANCH, f"origin/{DEV_BRANCH}"], cwd=self.root).returncode != 0:
                restore()
                fail(f"Could not switch to {DEV_BRANCH}. Your current build was not changed.")
        elif new_head != old_head:
            if subprocess.run(["git", "merge", "--ff-only", f"origin/{DEV_BRANCH}"], cwd=self.root).returncode != 0:
                restore()
                fail(f"Could not fast-forward {DEV_BRANCH}. Your current build was not changed.")
        if new_head == old_head and branch == DEV_BRANCH:
            ok(f"Already up to date on {DEV_BRANCH} ({new_head[:7]}).")
        else:
            ok(f"Updated to {DEV_BRANCH} ({new_head[:7]}).")
        return restore

    def update_zip(self, channel, tag, over_git=False):
        """Updates a zip download (no .git), or a git clone that git cannot update (`over_git`): checks for local
        changes, downloads the archive, unpacks it over the game's folder (leaving ZIP_PROTECTED alone), and returns a restore
        callback. A file is deleted only when the previous archive brought it (source_hashes; the first time over a clone:
        when git tracks it), so files of the player's own are never removed."""
        import zipfile
        state = self.setup.load_state()
        recorded = state.get("source_hashes") or {}
        tracked = git_index_paths(self.root) if over_git and not recorded else None
        if recorded:
            changed = [rel for rel, h in recorded.items() if file_sha256(self.root / rel) not in (None, h)]
        else:  # (the first time over a clone: the files that look edited since git last wrote them)
            changed = []
            for rel, (mtime, size) in sorted((tracked or {}).items()):
                try:
                    st = (self.root / rel).stat()
                except OSError:
                    continue
                if st.st_size & 0xffffffff != size or int(st.st_mtime) & 0xffffffff != mtime:
                    changed.append(rel)
        if changed and not ask(f"{len(changed)} source file(s) have local changes (e.g. {changed[0]}). Overwrite them?", False):
            fail(f"{len(changed)} source file(s) have local changes (e.g. {changed[0]}): they were kept, and the update was cancelled. "
                 f"To overwrite them, run {SETUP_CMD} --update in a terminal and answer y.")
        if channel == "stable":
            ref, label = tag, f"release {tag}"
        else:
            try:
                sha = str(self.github_get_json(f"/commits/{DEV_BRANCH}").get("sha") or "").strip()
            except Exception:
                sha = ""
            ref, label = DEV_BRANCH, f"{DEV_BRANCH} ({sha[:7]})" if sha else DEV_BRANCH

        self.build.mkdir(exist_ok=True)
        archive = self.build / "update-download.zip"
        unpack_dir = self.build / "update-unpack.tmp"
        backup_dir = self.build / "update-src.bak"
        shutil.rmtree(unpack_dir, ignore_errors=True)
        shutil.rmtree(backup_dir, ignore_errors=True)
        print(f"  Downloading {label}...", flush=True)
        try:
            with self.github_request(f"/zipball/{ref}", 60) as r, open(archive, "wb") as f:
                shutil.copyfileobj(r, f)
            with zipfile.ZipFile(archive) as zf:
                zf.extractall(unpack_dir)
                if not WINDOWS:  # (extractall drops the Unix modes: ./setup.sh and the tools' scripts stay executable)
                    for info in zf.infolist():
                        mode = (info.external_attr >> 16) & 0o777
                        if mode & 0o111 and not info.is_dir():
                            target = unpack_dir / info.filename
                            target.chmod(target.stat().st_mode | (mode & 0o111))
        except Exception as e:
            archive.unlink(missing_ok=True)
            shutil.rmtree(unpack_dir, ignore_errors=True)
            hint = ""
            if getattr(e, "code", None) in (403, 429) and not github_token():
                hint = ("\n         GitHub may be limiting requests without a login: wait an hour, or sign in with the GitHub "
                        "CLI (gh auth login) or set GH_TOKEN, then run the update again.")
            fail(f"Could not download or unpack {label} ({e}). Your current build was not changed.{hint}")
        archive.unlink(missing_ok=True)
        # (each by its name: MSYS2's Python writes paths with / when MSYSTEM is set, in an MSYS2 shell or in Git Bash, but iterdir()'s
        # own hold a \, and relative_to() then finds none of the files inside)
        subdirs = [unpack_dir / d.name for d in unpack_dir.iterdir() if d.is_dir()]
        src_root = subdirs[0] if len(subdirs) == 1 else unpack_dir

        # The source files about to be replaced or removed, backed up
        new_hashes = zip_source_files(src_root)
        new_files = list(new_hashes)
        new_set = set(new_files)
        # (removed: what the previous archive brought and this one no longer has, only inside the archive's folders)
        new_dirs = {rel.split("/", 1)[0] for rel in new_files if "/" in rel}
        removed = [rel for rel in recorded if rel not in new_set and "/" in rel and rel.split("/", 1)[0] in new_dirs
                   and rel.split("/", 1)[0] not in ZIP_PROTECTED and (self.root / rel).is_file()]
        if tracked is not None:  # (the first time over a clone: what git tracks, as a checkout would)
            removed = sorted(rel for rel in tracked if rel not in new_set and rel.split("/", 1)[0] not in ZIP_PROTECTED
                             and (self.root / rel).is_file())
        old_files = [rel for rel in new_files if (self.root / rel).is_file()] + removed
        backup_dir.mkdir(parents=True, exist_ok=True)
        for rel in old_files:
            dst = backup_dir / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(self.root / rel, dst)
        old_set = set(old_files)

        def restore():
            for rel in new_files:
                if rel not in old_set:
                    (self.root / rel).unlink(missing_ok=True)
            for rel in old_files:
                src = backup_dir / rel
                if src.is_file():
                    dst = self.root / rel
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(src, dst)
            shutil.rmtree(backup_dir, ignore_errors=True)

        try:
            for rel in removed:
                (self.root / rel).unlink(missing_ok=True)
            copied = 0
            for rel in new_files:
                dst = self.root / rel
                # (a file the new version does not change is left as it is, with its time: the build then recompiles
                # only what changed, not everything the archive brought)
                if rel in old_set and file_sha256(dst) == new_hashes[rel]:
                    continue
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src_root / rel, dst)
                copied += 1
        except OSError as e:
            shutil.rmtree(unpack_dir, ignore_errors=True)
            restore()
            fail(f"Could not unpack the new sources ({e}). Your current build was not changed.")
        shutil.rmtree(unpack_dir, ignore_errors=True)
        state = self.setup.load_state()
        state["source_hashes"] = {rel: file_sha256(self.root / rel) for rel in new_files}
        if over_git:
            state["zip_over_git"] = True
        self.setup.save_state(state)
        ok(f"Unpacked {label} ({copied} of its {len(new_files)} files changed, {len(removed)} removed).")
        return restore

    def fetch_update(self, channel, tag):
        """The new sources, with git or the source zip; returns the callback that puts the previous ones back (or None)."""
        if not (self.root / ".git").exists():
            return self.update_zip(channel, tag)
        problem = self.git_problem()
        state = self.setup.load_state()
        if problem is None and state.get("zip_over_git"):
            # (an earlier update unpacked the source zip over this clone: git sees those files as changes)
            if self.git_out("status", "--porcelain", "--untracked-files=no"):
                problem = "an earlier update replaced this clone's files from the source zip, so git sees them as changed"
            else:  # (the clone was put back in step with git: git updates it again)
                state.pop("zip_over_git", None)
                state.pop("source_hashes", None)
                self.setup.save_state(state)
        if problem is None:
            return self.update_git(channel, tag)
        warn(f"This folder is a git clone, but it cannot be updated with git: {problem}.")
        print(f"      Downloading the {'release' if channel == 'stable' else DEV_BRANCH + ' branch'}'s source zip from GitHub "
              "instead (no git needed): it replaces the source files,\n"
              "      and leaves assets/, build/, .git/ and any file of yours alone. "
              "(To update with git again later: install Git, then\n"
              "      `git fetch` and `git reset --hard origin/dev`, or the release's tag.)", flush=True)
        return self.update_zip(channel, tag, over_git=True)

    def run(self):
        """Fetches the update, runs the updated setup in a child process while keeping a copy of the current program, and puts the
        previous version back if anything fails."""
        args = self.setup.args
        print(color("1", f"\n{self.setup.game['title']} ({self.setup.game['project']}) update"))
        self.wait_for_exe()
        step(1, 2, "Fetching the latest sources")
        channel, tag = self.update_channel(args.channel)
        print(f"  Channel: {channel}" + (f" (release {tag})" if tag else f" ({DEV_BRANCH})"), flush=True)
        exe_bak = self.exe.with_name(self.exe.name + ".bak")
        state_bak = self.state_file.with_name(self.state_file.name + ".bak")
        exe_bak.unlink(missing_ok=True)
        state_bak.unlink(missing_ok=True)
        if self.exe.is_file():
            shutil.copy2(self.exe, exe_bak)
        had_state = self.state_file.is_file()
        if had_state:
            shutil.copy2(self.state_file, state_bak)
        try:
            restore_sources = self.fetch_update(channel, tag)
        except SystemExit:
            # (stopped before anything changed: no network, local changes...; the copies are not left behind)
            exe_bak.unlink(missing_ok=True)
            state_bak.unlink(missing_ok=True)
            raise

        step(2, 2, "Setting up the new version")
        child = [sys.executable, str(self.root / "tools" / "setup.py"), "--no-play"]
        if args.iso:
            child += ["--iso", os.path.abspath(args.iso)]
        if args.j:
            child += ["-j", str(args.j)]
        if args.force:
            child += ["--force"]
        child += self.setup.update_arguments()
        if subprocess.run(child, cwd=self.root).returncode != 0:
            warn("The update failed: putting the previous version back...")
            if restore_sources is not None:
                restore_sources()
            if state_bak.is_file():
                state_bak.replace(self.state_file)
            elif not had_state:
                self.state_file.unlink(missing_ok=True)
            if exe_bak.is_file():
                exe_bak.replace(self.exe)
            if self.setup.engine_fetch.git_problem(str(self.root)) is not None:  # (with git, restore_sources did it)
                try:
                    self.setup.engine_fetch.ensure(str(self.root))
                except SystemExit as e:
                    print(e)
            fail(f"The update did not succeed; your previous program was kept. (Run {SETUP_CMD} to rebuild it from the "
                 "previous sources.)")
        exe_bak.unlink(missing_ok=True)
        state_bak.unlink(missing_ok=True)
        shutil.rmtree(self.build / "update-src.bak", ignore_errors=True)
        if args.play or (not args.no_play and ask("Start the game now?", True)):
            return self.setup.play()
        return 0
