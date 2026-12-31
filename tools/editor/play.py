"""Cook and play one editor project in a private RAC1 installation."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def private_assets(source, target):
    """Reuse the extracted disc read-only. Windows may disallow directory links."""
    if target.exists():
        return
    if not (source / "disc" / "levels").is_dir():
        raise ValueError(f"No extracted levels in {source}. Run the game's setup first.")
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        staged = Path(tmp) / "assets"
        staged.mkdir()
        # RAC1 reads the extracted boot executable from dumps, even for a direct start.
        shutil.copytree(source / "dumps", staged / "dumps")
        for disc in source.glob("disc*"):
            if not disc.is_dir():
                continue
            try:
                (staged / disc.name).symlink_to(disc.resolve(), target_is_directory=True)
            except OSError:
                shutil.copytree(disc, staged / disc.name)
        for part in ("mrp", "pool", "level_cache", "overlay_map"):
            src = source / "generated" / part
            if src.is_dir():
                shutil.copytree(src, staged / "generated" / part)
        staged.rename(target)


def environment(home):
    # Drop inherited overrides (including settings, memory cards and testing switches).
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("RAC1_")}
    env.update(HOME=str(home), APPDATA=str(home), LOCALAPPDATA=str(home),
               XDG_CONFIG_HOME=str(home), XDG_DATA_HOME=str(home), XDG_CACHE_HOME=str(home / "cache"),
               RAC1_ASSETS=str(home / "assets"), RAC1_PROGRESS="0",
               RAC1_MODS="1", RAC1_MODS_FILE=str(home / "mods.txt"),
               RAC1_SAVES_DIR=str(home / "saves"), RAC1_MEMCARD_DIR=str(home / "card"),
               RAC1_ADVANCED_FILE=str(home / "advanced.txt"),
               RAC1_GRAPHICS_FILE=str(home / "graphics.txt"), RAC1_CONTROLS_FILE=str(home / "controls.txt"))
    return env


class Project:
    def __init__(self, game, assets, mod, level=None, exe=None):
        self.game = Path(game).resolve()
        self.exe = Path(exe).resolve() if exe else self.game / "build" / (
            "rac1-native.exe" if os.name == "nt" else "rac1-native")
        self.assets = Path(assets).resolve()
        self.mod = Path(mod).resolve()
        self.level = level
        self.home = self.mod.parent / ".rac-editor" / self.mod.name

    def run(self, play, allow_code=False):
        if not self.exe.is_file():
            raise ValueError(f"Game program missing. Build or select {self.exe} first.")
        mods = self.home / "mods"
        if mods.resolve() != mods or (self.home / "assets").is_symlink():
            raise ValueError(f"Cannot safely stage a game through a link in {self.home}.")
        self.home.mkdir(parents=True, exist_ok=True)
        private_assets(self.assets, self.home / "assets")
        env = environment(self.home)
        # Stable paths for the plugin's CMake cache. Only stage this one mod.
        staged = mods / self.mod.name
        if staged.exists():
            shutil.rmtree(staged)
        shutil.copytree(self.mod, staged)
        env["RAC1_MODS_DIR"] = str(mods)
        code = (staged / "plugin").is_dir()
        if code and not allow_code:
            raise ValueError("This project contains native code. Confirm the plugin before building.")
        choice = "on-code" if code else "on"
        (self.home / "mods.txt").write_text(f"{staged.name} {choice}\n", encoding="utf-8")

        def launch(*args):
            log = self.home / ("setup.log" if args[0] == "--setup" else "game.log")
            with log.open("wb") as stream:
                result = subprocess.run([str(self.exe), *args], cwd=self.game, env=env,
                                        stdout=stream, stderr=subprocess.STDOUT)
            if result.returncode:
                with log.open("rb") as stream:
                    stream.seek(max(0, log.stat().st_size - 1400))
                    tail = stream.read().decode("utf-8", errors="replace")
                raise RuntimeError(f"Game exited with code {result.returncode}. See {log}\n{tail}")

            # A rejected plugin can leave the game playable and return exit code zero.
            if args[0] == "--play-edit" and code:
                prefix = f"[mods] {staged.name}: its code "
                with log.open(encoding="utf-8", errors="replace") as stream:
                    for line in stream:
                        if line.startswith(prefix) and not line.startswith(prefix + "loaded"):
                            raise RuntimeError(f"{line.strip()}\nSee {log}")

        level = self.level
        if level is None:
            level = json.loads((staged / "mod.json").read_text(encoding="utf-8"))["level"]["id"]
            launch("--setup", "--level-mod", staged.name)
        if code:
            launch("--setup", "--mod-plugin", staged.name)
        if play:
            launch("--play-edit", str(mods), str(level))
