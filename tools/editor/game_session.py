#!/usr/bin/env python3
"""tools/editor/game_session.py - the editor's level open in the game (docs/editor.md, "The in-game edit mode", step E5):
the game started on the level in its edit mode (`--edit`), held, and kept in step with the editor's model.

The model (level_model.LevelModel: a level mod's level.txt; gameplay_model.GameplayModel: one of RAC1's own levels) is the
truth: the game shows a change at once (`preview`, in its memory only), the model writes it, and `cook_and_reload` makes
the level's files from the model and has the game load them, without leaving the game.

    s = GameSession(model, game=<rac1 checkout>, assets=<its assets>, mod=<the mod's folder>, level=<0..18, a document's>)
    s.start()                     the mod cooked, the game started on its level; then s.poll() until s.state == "held"
    s.poll()                      called often (the window's timer): what happened since, as (what, entity or text):
                                  ("held", None) the level loaded and held; ("picked", entity | None) clicked in the game's
                                  window; ("moved", entity) dragged there, the model already changed; ("status", text);
                                  ("error", text); ("closed", None) the game gone
    s.select(entity) / s.preview(entity)     the editor's selection, the editor's move shown in the game
    s.cook_and_reload()           Save, Cook, Reload; held again at the level's start ("held")
    s.play() / s.hold() / s.close()

An entity of the model is named in the game by: a level.txt object its name (`name=`), else "object:<its order among the
object lines>"; a trigger or a path its name; a level.txt moby or a document's moby "moby:<uid>"; the hero "hero"; a rail, a
checkpoint or an entry "<kind>:<section>:<name>"; a document's tie or shrub the game's at the same place. A section's entities
not loaded now have no name there: edited in the editor alone, seen after the reload.
"""
import json
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import edit_link  # noqa: E402


def mod_of(level_txt):
    """A level.txt's mod folder (<mod>/level/level.txt)."""
    return os.path.dirname(os.path.dirname(os.path.abspath(level_txt)))


SETTLE = 5  # (game frames after a level's start before it is held: the first has no picture yet, the next ones are dark)


class GameSession:
    def __init__(self, model, game, assets, mod, level=None, env=None, prefix=(), log=None):
        self.model = model
        self.document = level is not None      # (one of the game's own levels: a gameplay document; else a level mod)
        self.game, self.assets, self.mod = (os.path.abspath(p) for p in (game, assets, mod))
        self.level = level
        self.extra_env = dict(env or {})
        self.prefix = list(prefix)             # (before the game's command: the checks' memory limit)
        self.log = log or os.path.join(self.mod, "..", ".%s-edit.log" % os.path.basename(self.mod))
        self.settled = False
        self.state = "off"                     # off, starting, cooking, loading, held, playing
        self.proc = self.link = self.cooker = None
        self.after_cook = None
        self.ids, self.by_id, self.listed = {}, {}, {}
        if self.document:
            self.level_id = None
        else:
            with open(os.path.join(self.mod, "mod.json"), encoding="utf-8") as f:
                self.level_id = json.load(f)["level"]["id"]

    # ---- the files ----
    def environment(self):
        env = dict(os.environ)
        env.update(RAC1_ASSETS=self.assets, RAC1_MODS="1", RAC1_MODS_DIR=os.path.dirname(self.mod),
                   RAC1_GOTO="%s@80" % (self.level if self.document else self.level_id))
        env.update(self.extra_env)
        return env

    def _cook(self, then):
        """The model's saved file made into the files the game reads; `then` called once they are (a document's at once, a
        level mod's by the game's own setup, which poll() waits for)."""
        if self.document:
            paths = self.model.cook(self.assets, self.mod)  # (ValueError: what does not fit, said by the caller)
            then()
            return [("status", "cooked %d files into %s" % (len(paths), self.mod))]
        exe = os.path.join(self.game, "build", "rac1-native")
        self.cook_log = open(self.log + ".setup", "w+b")
        env = self.environment()
        env.pop("RAC1_GOTO", None)
        self.cooker = subprocess.Popen(self.prefix + [exe, "--setup", "--level-mod", os.path.basename(self.mod)], cwd=self.game,
                                       env=env, stdout=self.cook_log, stderr=subprocess.STDOUT, start_new_session=True)
        self.after_cook = then
        self.before_cook, self.state = self.state, "cooking"
        return [("status", "the game's setup composes the level")]

    def start(self):
        if self.state != "off":
            raise ValueError("the game is open already")
        self.model.save()
        return self._cook(self._launch)

    def _launch(self):
        with open(self.log, "wb") as f:
            self.proc = subprocess.Popen(self.prefix + [os.path.join(self.game, "build", "rac1-native"), "--edit", "0"], cwd=self.game,
                                         env=self.environment(), stdout=f, stderr=subprocess.STDOUT, start_new_session=True)
        self.state = "starting"

    def cook_and_reload(self):
        if self.state not in ("held", "playing"):
            raise ValueError("the game is not ready (%s)" % self.state)
        self.model.save()
        return self._cook(self._reload)

    def _reload(self):
        self.link.events.clear()
        r = self.link.request("reload")
        if not r.get("ok"):
            self.state = "held"
            raise ValueError(r.get("error", "reload refused"))
        self.state = "loading"

    # ---- the game's events ----
    def poll(self):
        out = []
        try:
            if self.state == "cooking":
                code = self.cooker.poll()
                if code is None:
                    return out
                self.cook_log.seek(0)
                lines = self.cook_log.read().decode("utf-8", "replace").strip().splitlines()
                self.cook_log.close()
                self.state, then = self.before_cook, self.after_cook
                if code != 0:
                    return [("error", "the level was not composed: " + (lines or ["?"])[-1])]
                then()
                return [("status", "the level composed")]
            if self.proc is not None and self.proc.poll() is not None:
                code = self.proc.returncode
                self._gone()
                return [("closed", None)] if code == 0 else [("error", "the game ended (%s): see %s" % (code, self.log)), ("closed", None)]
            if self.state == "starting":
                try:
                    port = edit_link.port_from_log(self.log, timeout=0.0)
                except TimeoutError:
                    return out
                self.link = edit_link.GameLink(port)
                self.link.request("play", until="level", id=self.level if self.document else self.level_id)
                self.state = "loading"
                return [("status", "the game loads the level")]
            if self.link is None:
                return out
            for ev in self.link.poll():
                out += self._event(ev)
        except ValueError as err:
            out.append(("error", str(err)))
        except OSError:  # (the link closed: the game's window was closed, or it stopped)
            if self.proc is not None:
                try:
                    self.proc.wait(5)
                except subprocess.TimeoutExpired:
                    pass
            self._gone()
            out.append(("closed", None))
        return out

    def _event(self, ev):
        kind = ev["event"]
        if kind == "level_loaded":
            self.settled = False
        if kind == "paused" and self.state == "loading" and not self.settled:
            self.settled = True
            self.link.request("step", n=SETTLE)
            return []
        if kind == "paused" and self.state in ("loading", "playing"):
            self.state = "held"
            self._match()
            return [("held", None)]
        if kind in ("undo", "redo"):  # (Ctrl+Z, Ctrl+Y in the game's window)
            return [(kind, None)]
        if kind == "look_at":  # (the Look window's: what is under the point clicked)
            return [("look_at", ev)]
        if kind == "picked":
            return [("picked", self.by_id.get(ev["id"]) and self._entity(ev["id"]))]
        if kind == "moved":
            e = self._entity(ev["id"])
            if e is None:
                return [("status", "%s is the game's own: not in the level's source, its move is not kept" % ev["id"])]
            # (by how far it went, not to where it is: the game's places carry the level's offset, and where its code put it)
            e.move_by(*[round(float(b) - float(a), 3) for a, b in zip(ev["from"], ev["pos"])])
            return [("moved", e)]
        return []

    def _gone(self):
        if self.link is not None:
            self.link.close()
        self.proc = self.link = None
        self.ids, self.by_id = {}, {}
        self.state = "off"

    # ---- the model's entities and the game's ----
    @staticmethod
    def key(ent):
        """What names an entity of the model across its edits (the model makes its entities anew at each listing)."""
        rec = getattr(ent, "record", None)
        return id(rec) if rec is not None else id(ent.entry)

    def _match(self):
        if self.document:
            self.link.request("scenery", on=True)  # (its ties and shrubs too; a game without the command: an error answered, none listed)
        listed = {}
        for g in self.link.request("entities").get("entities", []):
            if g["id"]:
                listed.setdefault(g["id"], g)
        self.listed = listed
        self.ids, self.by_id = {}, {}
        for ent, gid in names(self.model, listed):
            if gid in listed and gid not in self.by_id:
                self.ids[self.key(ent)] = gid
                self.by_id[gid] = self.key(ent)

    def _entity(self, gid):
        k = self.by_id.get(gid)
        return next((e for e in self.model.entities() if self.key(e) == k), None) if k is not None else None

    def game_id(self, ent):
        return self.ids.get(self.key(ent)) if ent is not None else None

    # ---- the editor's side ----
    def select(self, ent):
        if self.state != "held":
            return False
        gid = self.game_id(ent)
        self.link.request("select", ids=[gid] if gid else [])
        return gid is not None

    def preview(self, ent, moved):
        """The entity, just moved by `moved` (x, y, z) in the model, moved as far in the game; False when the game cannot
        show it before the reload."""
        gid = self.game_id(ent)
        if self.state != "held" or gid is None:
            return False
        g = next((x for x in self.link.request("entities")["entities"] if x["id"] == gid), None)
        if g is None:
            return False
        return bool(self.link.request("preview", id=gid, pos=[a + b for a, b in zip(g["pos"], moved)]).get("ok"))

    def look_at(self, ent, distance=12.0):
        """The game's view turned to an entity, from `distance` units away and above."""
        gid = self.game_id(ent)
        if self.state != "held" or gid is None:
            return False
        g = next((x for x in self.link.request("entities")["entities"] if x["id"] == gid), None)
        if g is None:
            return False
        c = g["sphere"][:3] if g.get("sphere") else g["pos"]
        view = self.link.request("camera")
        yaw, pitch = view.get("yaw", 0.0), -25.0
        ray = edit_link.view_ray(yaw, pitch, 60.0, 1.0, 0.0, 0.0)
        d = max(distance, 3.0 * g["sphere"][3] if g.get("sphere") else 0.0)
        self.link.request("camera", pos=[c[k] - d * ray[k] for k in range(3)], yaw=yaw, pitch=pitch)
        return True

    def play(self):
        if self.state == "held":
            self.link.request("revert")  # (played from the level as it was loaded: the previews are not the cooked level)
            self.link.request("play")
            self.state = "playing"

    def hold(self):
        if self.state == "playing":
            self.link.request("pause")
            self.state = "held"
            self._match()

    def request(self, cmd, **fields):
        """The Look window's requests (look_model.LookModel), while the game is held."""
        if self.state != "held":
            raise ValueError("the game is not held on the level (%s)" % self.state)
        return self.link.request(cmd, **fields)

    def close(self):
        if self.cooker is not None and self.cooker.poll() is None:
            self.cooker.terminate()
            self.cooker.wait()
        if self.link is not None:
            try:
                self.link.request("quit")
            except OSError:
                pass
        if self.proc is not None:
            try:
                self.proc.wait(20)
            except subprocess.TimeoutExpired:
                self.proc.terminate()
        self._gone()


def names(model, listed):
    """Each entity of the model the game may have, with its name there: [(entity, id)] (this file's head says how). `listed`:
    the game's entities by id (the uid the composer leaves to the hero is the one whose class is another)."""
    ents = model.entities()
    if hasattr(model, "gameplay_file"):
        out = [(e, "moby:%d" % e.record["uid"]) for e in ents if e.kind == "moby"]
        there = {}  # (a tie or a shrub has no number of its own: by its place, to the hundredth)
        for g in listed.values():
            if g["kind"] in ("tie", "shrub"):
                there.setdefault((g["kind"],) + tuple(round(v, 2) for v in g["pos"]), []).append(g["id"])
        for e in ents:
            if e.kind in ("tie", "shrub") and e.position():
                at = there.get((e.kind,) + tuple(round(v, 2) for v in e.position()))
                if at:
                    out.append((e, at.pop(0)))
        return out
    out, objects, uid = [], 0, 0
    sections = [e["args"][0] for e in model.doc["entries"] if e.get("key") == "section"]  # (the game's: main 0, then in their order)
    for e in ents:
        if e.kind == "object":
            given = [a[5:] for a in e.args if a.startswith("name=")]
            out.append((e, given[0] if given else "object:%d" % objects))
            objects += 1
        elif e.kind in ("rail", "checkpoint", "entry"):
            out.append((e, "%s:%d:%s" % (e.kind, 0 if e.section is None else 1 + sections.index(e.section), e.args[0])))
        elif e.section is not None:
            continue
        elif e.kind == "moby":
            uid += 1
            g = listed.get("moby:%d" % uid)
            if g is not None and g["class"] != e.args[0]:
                h = listed.get("moby:%d" % (uid + 1))
                if h is None or h["class"] != e.args[0]:
                    continue  # (neither is this line's: not named rather than named wrong)
                uid += 1
            out.append((e, "moby:%d" % uid))
        elif e.kind in ("trigger", "path"):
            out.append((e, e.args[0]))
        elif e.kind == "hero":
            out.append((e, "hero"))
    return out
