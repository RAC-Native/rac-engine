"""Private copies and Play isolation. No game, GUI or player data needed."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/editor"))
from open_arena import private_copy
from level_model import LevelModel
from play import Project


class Arena(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.game = Path(tmp.name).resolve()
        self.mods = self.game / "mods"
        self.src = self.mods / "night-arena"
        (self.src / "level").mkdir(parents=True)
        (self.src / "mod.json").write_text('{"level":{"id":"night-arena"}}')
        (self.src / "level/level.txt").write_bytes(b"object flame 14 14 -0.7 0 name=ne\r\n")
        (self.src / ".bundled-mod").touch()

    def test_reopen(self):
        path = private_copy(self.mods)
        mod = path.parents[1]
        self.assertEqual(json.loads((mod / "mod.json").read_text())["level"]["id"], mod.name)
        self.assertFalse((mod / ".bundled-mod").exists())
        original = path.read_bytes()
        model = LevelModel(str(path))
        model.save()
        self.assertEqual(original, path.read_bytes())
        model.entity(1).move_by(3, 0, 0)
        model.save()
        self.assertIn(b"17 14", private_copy(self.mods).read_bytes())
        self.assertEqual(original, (self.src / "level/level.txt").read_bytes())
        path.unlink()
        with self.assertRaises(ValueError):
            private_copy(self.mods)

    @patch.dict(os.environ, RAC1_GOTO="wrong", RAC1_SAVES_DIR="wrong", RAC1_DEBUG_TOOLS="1")
    @patch("play.subprocess.run")
    def test_launch(self, run):
        mod = private_copy(self.mods).parents[1]
        (mod / "plugin").mkdir()
        project = Project(self.game, self.game / "assets", mod, exe=sys.executable)
        (project.assets / "disc/levels").mkdir(parents=True)
        (project.assets / "dumps").mkdir()
        (project.assets / "dumps/boot").write_bytes(b"boot")
        run.return_value.returncode = 0
        with self.assertRaises(ValueError):
            project.run(True)
        run.assert_not_called()
        project.run(True, allow_code=True)
        self.assertEqual((project.home / "assets/dumps/boot").read_bytes(), b"boot")
        self.assertEqual([c[0][0][1] for c in run.call_args_list], ["--setup", "--setup", "--play-edit"])
        args, kwargs = run.call_args
        self.assertEqual(args[0][-1], "my-arena")
        env = kwargs["env"]
        self.assertNotIn("RAC1_DEBUG_TOOLS", env)
        self.assertNotIn("RAC1_GOTO", env)
        for key in ("APPDATA", "HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "RAC1_SAVES_DIR",
                    "RAC1_ASSETS", "RAC1_MEMCARD_DIR", "RAC1_MODS_FILE"):
            self.assertEqual(os.path.commonpath([env[key], project.home]), str(project.home))


if __name__ == "__main__":
    unittest.main()
