#!/usr/bin/env python3
"""tools/editor/rac_editor.py - the editor's first form: a level's entities seen from above, selected, moved, edited and
saved (docs/modding.md, section 7, step M5). Python 3 with Tk alone.

    python3 tools/editor/rac_editor.py <level.txt | a RAC3 level's gameplay source, .json> [--iso <RAC3 disc>]
    python3 tools/editor/rac_editor.py --rac1 <rac1 assets> <level 0-18> [--mod <mod dir>] [--game <rac1 checkout>]
    python3 tools/editor/rac_editor.py <a level mod's level/level.txt> --game <rac1 checkout> [--assets <rac1 assets>]

With --rac1, one of RAC1's original levels: its gameplay file opened as a document (written beside the mod, as
<mod dir>/../levelNN.json, and opened again from there next time), its collision drawn as the ground; Copy (Ctrl+D) puts
a copy of the selected moby, tie or shrub 2 units along x, Remove (Delete) takes a moby out, Page Up / Page Down raise
or lower the selection 0.25, Save (Ctrl+S) writes the document, Cook writes the mod's disc files (the gameplay file, its
PAL twin, data.wad when a tie's collision moved) into the mod. The mod dir defaults to ./rac1-mods/levelNN-edit.

With --game (a rac1 checkout whose build/rac1-native has the edit mode), the level is edited in the game too
(game_session.py): Game saves, cooks and opens the game held on the level; what is selected in one window is selected in
the other; an object dragged by its arrows in the game's window, or on the map, moves in both; Reload (F5) saves, cooks and
has the game load the level as it now is; Play / Hold lets the game run and holds it again. Look opens the level's lights,
materials and sky (look_panel.py: with the game on Graphics: Enhanced), seen in the game as they are changed.

The map has the level's ground under the entities, shaded by height (viewport.py, the same scene its headless preview
draws): a level.txt's own collision OBJ; a RAC3 level's terrain chunks, with its disc (read only).

The map shows the level's entities seen from above (x to the right, y up, the game's units): objects as dots, trigger
boxes as rectangles, rails and paths as lines, each kind in its colour. Click selects (the list on the right too); drag
moves in x and y; the line's text can be edited in the box under the list (Apply); Save writes the file (the title shows
* while there are changes). Every change goes through level_model.py, so the file differs only on the edited lines.
The wheel zooms, the right button pans.

Undo (Ctrl+Z) and Redo (Ctrl+Y) go back and forth through the edits since the file was opened, saved or not.

What it is not yet (section 7): the meshes on the map.
"""
import json
import os
import sys
import tkinter as tk
from tkinter import messagebox

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import level_model as lm  # noqa: E402
from history import History  # noqa: E402

COLOURS = {"tie": "#607080", "shrub": "#50a050", "moby": "#e0a030", "object": "#40a0e0", "hero": "#30d060", "ship": "#30d060", "checkpoint": "#d040d0",
           "entry": "#d0d040", "trigger": "#e04040", "rail": "#a0a0a0", "path": "#80c0c0"}


def source_of(ent):
    """What an entity is in the level's source: a document's record, a level.txt's line (the same object at each listing)."""
    return ent.record if hasattr(ent, "record") else ent.entry


class Editor:
    def __init__(self, root, path, iso=None, rac1=None, session=None):
        self.root = root
        self.rac1 = rac1  # (assets, level, mod dir, game checkout) with --rac1
        self.model = lm.open_model(path)
        self.history = History(self.model.doc)
        self.session = session(self.model) if session is not None else None  # (game_session.GameSession: with --game)
        self.ground = []  # (x, y, r, colour) under the entities: a RAC3 level's terrain with its disc
        self.ground_tris = []  # ((x, y) x 3, colour): a level.txt's own ground (its collision OBJ)
        if iso is None and "entries" in getattr(self.model, "doc", {}):
            import viewport
            scene = viewport.Scene()
            viewport.add_level_ground(scene, self.model, os.path.dirname(os.path.abspath(path)))
            if scene.tris:
                tops = [max(p[2] for p in t[:3]) for t in scene.tris]
                lo, hi = min(tops), max(tops)
                for top, t in sorted(zip(tops, scene.tris), key=lambda a: a[0]):
                    shade = 0.35 + 0.65 * (top - lo) / max(hi - lo, 1e-3)
                    rgb = tuple(min(255, int(255 * c * shade)) for c in viewport.GROUND["collision"])
                    self.ground_tris.append(([(p[0], p[1]) for p in t[:3]], "#%02x%02x%02x" % rgb))
        if iso is not None:
            import rac3_world
            import viewport
            scene = viewport.Scene()
            viewport.add_rac3_world(scene, self.model, rac3_world.read_world(iso, self.model.doc["level"]))
            tf = [d for d in scene.discs if d[4] == "tfrag"]
            lo, hi = min(d[2] for d in tf), max(d[2] for d in tf)
            for x, y, top, r, _ in sorted(tf, key=lambda d: d[2]):
                shade = 0.35 + 0.65 * (top - lo) / max(hi - lo, 1e-3)
                rgb = tuple(min(255, int(255 * c * shade)) for c in viewport.GROUND["tfrag"])
                self.ground.append((x, y, r, "#%02x%02x%02x" % rgb))
        if rac1 is not None:
            self.ground_cells(rac1[0], rac1[1])
        self.scale = 4.0
        self.cx, self.cy = 0.0, 0.0  # the map's centre in game units
        self.selected = None
        self.drag = None
        root.geometry("1200x800")
        self.canvas = tk.Canvas(root, background="#1c1c22", highlightthickness=0)
        self.canvas.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        side = tk.Frame(root)
        side.pack(side=tk.RIGHT, fill=tk.Y)
        self.listbox = tk.Listbox(side, width=52, font=("monospace", 9))
        self.listbox.pack(fill=tk.BOTH, expand=True)
        self.listbox.bind("<<ListboxSelect>>", self.on_list)
        self.line = tk.Entry(side, font=("monospace", 9))
        self.line.pack(fill=tk.X)
        buttons = tk.Frame(side)
        buttons.pack(fill=tk.X)
        tk.Button(buttons, text="Apply", command=self.apply).pack(side=tk.LEFT)
        tk.Button(buttons, text="Undo", command=self.undo).pack(side=tk.LEFT)
        tk.Button(buttons, text="Redo", command=self.redo).pack(side=tk.LEFT)
        tk.Button(buttons, text="Save", command=self.save).pack(side=tk.RIGHT)
        if rac1 is not None:
            more = tk.Frame(side)
            more.pack(fill=tk.X)
            for text, cmd in (("Copy", self.copy), ("Remove", self.remove), ("Up", lambda: self.raise_by(0.25)),
                              ("Down", lambda: self.raise_by(-0.25)), ("Cook", self.cook)):
                tk.Button(more, text=text, command=cmd).pack(side=tk.LEFT)
            root.bind("<Control-d>", lambda e: self.copy())
            root.bind("<Delete>", lambda e: self.remove())
        root.bind("<Prior>", lambda e: self.raise_by(0.25))
        root.bind("<Next>", lambda e: self.raise_by(-0.25))
        if self.session is not None:
            game = tk.Frame(side)
            game.pack(fill=tk.X)
            self.look = None  # (look_panel.LookPanel, once opened)
            for text, cmd in (("Game", self.game_open), ("Find", self.game_find), ("Reload", self.game_reload), ("Look", self.look_open)):
                tk.Button(game, text=text, command=cmd).pack(side=tk.LEFT)
            self.play_button = tk.Button(game, text="Play", command=self.game_play)
            self.play_button.pack(side=tk.LEFT)
            self.game_status = tk.Label(game, anchor="w", text="the game is not open")
            self.game_status.pack(side=tk.LEFT, fill=tk.X)
            root.bind("<F5>", lambda e: self.game_reload())
            root.protocol("WM_DELETE_WINDOW", self.close)
            root.after(50, self.game_poll)
        root.bind("<Control-s>", lambda e: self.save())
        root.bind("<Control-z>", lambda e: self.undo())
        root.bind("<Control-y>", lambda e: self.redo())
        root.bind("<Control-Shift-Z>", lambda e: self.redo())
        self.status = tk.Label(side, anchor="w")
        self.status.pack(fill=tk.X)
        self.canvas.bind("<Button-1>", self.on_press)
        self.canvas.bind("<B1-Motion>", self.on_drag)
        self.canvas.bind("<ButtonRelease-1>", self.on_release)
        self.canvas.bind("<Button-3>", self.on_pan_start)
        self.canvas.bind("<B3-Motion>", self.on_pan)
        self.canvas.bind("<MouseWheel>", lambda e: self.zoom(1.2 if e.delta > 0 else 1 / 1.2))
        self.canvas.bind("<Button-4>", lambda e: self.zoom(1.2))
        self.canvas.bind("<Button-5>", lambda e: self.zoom(1 / 1.2))
        self.canvas.bind("<Configure>", lambda e: self.redraw())
        self.fit()
        self.refresh()

    def ground_cells(self, assets, level):
        """A rac1 level's collision seen from above: each 4-unit column of its grid that holds faces, shaded by the
        highest point in it (data.wad, tools/cook/rac1_collision.py)."""
        import rac1_collision
        dw = rac1_collision.DataWad(open(os.path.join(assets, "disc", "levels", "level%02d" % level, "data.wad"), "rb").read())
        st, sz = dw.collision_span()
        coll = rac1_collision.Collision(dw.data[st:st + sz])
        top = {}
        for (z, y, x), (points, faces) in coll.cells.items():
            if faces:
                c = rac1_collision._centre((z, y, x))
                h = max(rac1_collision._point(w, c)[2] for w in points)
                top[(x, y)] = max(top.get((x, y), h), h)
        if not top:
            return
        lo, hi = min(top.values()), max(top.values())
        for (x, y), h in top.items():
            shade = 0.3 + 0.7 * (h - lo) / max(hi - lo, 1e-3)
            g = int(150 * shade)
            self.ground.append((x * 4 + 2, y * 4 + 2, 2.2, "#%02x%02x%02x" % (int(g * 0.8), g, int(g * 0.9))))

    def after_edit(self, ent=None, tell=False):
        """The list and the map made again after a change, a step for undo; `ent` (as it was listed before) selected again."""
        self.history.record()
        self.refresh()
        if ent is not None:
            self.select(self.same(ent), tell)

    def places(self):
        return {id(source_of(e)): e.position() for e in self.model.entities()}

    def stepped(self, what):
        """One step of the history (or an edit by its line), what it moved also moved in the game."""
        held = self.session is not None and self.session.state == "held"
        was = self.places() if held else {}
        if not what():
            return
        self.refresh()
        if held:
            unseen = 0
            for e in self.entities:
                a, b = was.pop(id(source_of(e)), None), e.position()
                if a is None or (a != b and not self.session.preview(e, [q - p for p, q in zip(a, b)])):
                    unseen += 1
            self.game_status.config(text="seen in the game after Reload" if unseen or was else "held on the level")
        self.select(self.same(self.selected) if self.selected is not None else None)

    def undo(self):
        self.stepped(self.history.undo)

    def redo(self):
        self.stepped(self.history.redo)

    def copy(self):
        if self.selected is None:
            return
        try:
            e = self.model.copy(self.selected, 2.0, 0.0, 0.0)
        except ValueError as err:
            messagebox.showerror("rac-editor", str(err))
            return
        self.after_edit(e, tell=True)

    def remove(self):
        if self.selected is None:
            return
        try:
            self.model.remove(self.selected)
        except ValueError as err:
            messagebox.showerror("rac-editor", str(err))
            return
        self.selected = None
        self.after_edit()

    def raise_by(self, dz):
        if self.selected is not None and self.selected.position() is not None:
            self.selected.move_by(0, 0, dz)
            self.game_preview((0, 0, dz))
            self.after_edit(self.selected)

    def cook(self):
        assets, level, mod, _ = self.rac1
        try:
            paths = self.model.cook(assets, mod)
        except ValueError as err:
            messagebox.showerror("rac-editor", str(err))
            return None
        self.status.config(text=f"cooked {len(paths)} files into {mod}")
        return paths

    # ---- the level in the game (--game) ----
    def game_try(self, what):
        """A step of the session's, its outcome told: `what` returns events, or raises what is wrong."""
        try:
            self.game_events(what() or [])
        except (ValueError, OSError) as err:
            messagebox.showerror("rac-editor", str(err))

    def game_open(self):
        self.game_try(self.session.start)
        self.saved()

    def game_reload(self):
        self.game_try(self.session.cook_and_reload)
        self.saved()

    def game_find(self):
        self.game_try(lambda: None if self.session.look_at(self.selected) else [("status", "not in the game now")])

    def game_play(self):
        self.game_try(self.session.hold if self.session.state == "playing" else self.session.play)
        self.play_button.config(text="Hold" if self.session.state == "playing" else "Play")

    def look_open(self):
        if self.look is None:
            import look_model
            import look_panel
            self.look = look_panel.LookPanel(self.root, look_model.LookModel(self.session.request), os.path.basename(self.session.mod),
                                             self.look_click)
        self.look.show()
        if self.session.state == "held":
            self.look.load()

    def look_click(self, on):
        if self.session.state == "held":  # (the game's window: a left click looks at its point, or selects)
            self.session.request("look_at", click=on)

    def game_preview(self, moved):
        if self.session is not None and self.session.state == "held" and not self.session.preview(self.selected, moved):
            self.game_status.config(text="seen in the game after Reload")

    def game_poll(self):
        self.game_try(self.session.poll)
        self.root.after(50, self.game_poll)

    def game_events(self, events):
        for what, value in events:
            if what == "held":
                self.play_button.config(text="Play")
                self.game_status.config(text="held on the level")
                self.session.select(self.selected)
                if self.look is not None:
                    self.look_click(self.look.visible())
                    self.look.load()
            elif what == "look_at":
                if self.look is not None:
                    self.look.looked(value)
            elif what == "picked":
                self.select(value and self.same(value), tell=False)
            elif what == "moved":
                self.after_edit(value)
            elif what in ("undo", "redo"):
                getattr(self, what)()
            elif what in ("status", "error"):
                self.game_status.config(text=value[:90])
                if what == "error":
                    messagebox.showerror("rac-editor", value)
            elif what == "closed":
                self.game_status.config(text="the game is not open")

    def same(self, ent):
        """The listed entity that is `ent` (a listing makes its entities anew)."""
        return next((e for e in self.entities if source_of(e) is source_of(ent)), None)

    def close(self):
        unsaved = self.model.changed() or (self.look is not None and self.look.model.dirty())
        if unsaved and not messagebox.askokcancel("rac-editor", "Close without saving the changes?"):
            return
        self.session.close()
        self.root.destroy()

    # (game units <-> the canvas)
    def to_screen(self, x, y):
        w, h = max(self.canvas.winfo_width(), 2), max(self.canvas.winfo_height(), 2)
        return w / 2 + (x - self.cx) * self.scale, h / 2 - (y - self.cy) * self.scale

    def to_game(self, sx, sy):
        w, h = max(self.canvas.winfo_width(), 2), max(self.canvas.winfo_height(), 2)
        return self.cx + (sx - w / 2) / self.scale, self.cy - (sy - h / 2) / self.scale

    def fit(self):
        pts = [p for e in self.model.entities() if e.section is None for p in e.points()] or [(0, 0, 0)]
        if self.ground:
            pts = [(x + s * r, y + s * r, 0) for x, y, r, _ in self.ground for s in (-1, 1)]
        elif self.ground_tris:
            pts = [(p[0], p[1], 0) for t, _ in self.ground_tris for p in t]
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        self.cx, self.cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
        span = max(max(xs) - min(xs), max(ys) - min(ys), 10)
        self.scale = 700 / span

    def refresh(self):
        self.entities = self.model.entities()
        self.listbox.delete(0, tk.END)
        for e in self.entities:
            p = e.position()
            self.listbox.insert(tk.END, f"{e.id:3} {e.kind:10} {e.name()[:16]:16} {p[0]:8.2f} {p[1]:8.2f} {p[2]:7.2f} {e.section or ''}")
        self.root.title(("* " if self.model.changed() else "") + f"rac-editor - {self.model.path}")
        self.redraw()

    def redraw(self):
        c = self.canvas
        c.delete("all")
        for t, colour in self.ground_tris:
            c.create_polygon(*[v for p in t for v in self.to_screen(*p)], fill=colour, outline="", tags="ground")
        for x, y, r, colour in self.ground:
            (x0, y0), (x1, y1) = self.to_screen(x - r, y + r), self.to_screen(x + r, y - r)
            c.create_oval(x0, y0, x1, y1, fill=colour, outline="", tags="ground")
        for e in self.entities:
            colour = COLOURS.get(e.kind, "#c0c0c0")
            width = 3 if e is self.selected else 1
            pts = e.points()
            tag = f"e{e.id}"
            if e.kind == "trigger" and len(pts) == 2:
                (x0, y0), (x1, y1) = self.to_screen(*pts[0][:2]), self.to_screen(*pts[1][:2])
                c.create_rectangle(x0, y0, x1, y1, outline=colour, width=width, tags=tag)
            elif len(pts) > 1:
                flat = [v for p in pts for v in self.to_screen(*p[:2])]
                c.create_line(*flat, fill=colour, width=width, tags=tag)
            p = e.position()
            sx, sy = self.to_screen(p[0], p[1])
            r = 5 if e is self.selected else 3
            c.create_oval(sx - r, sy - r, sx + r, sy + r, fill=colour, outline="white" if e is self.selected else colour, tags=tag)
        self.status.config(text=f"{len(self.entities)} entities; zoom {self.scale:.2f} px/unit")

    def select(self, ent, tell=True):
        self.selected = ent
        if tell and self.session is not None:  # (told to the game, but for what it told us)
            self.session.select(ent)
        self.line.delete(0, tk.END)
        if ent is not None:
            self.line.insert(0, ent.text())
            i = self.entities.index(ent)
            self.listbox.selection_clear(0, tk.END)
            self.listbox.selection_set(i)
            self.listbox.see(i)
        self.redraw()

    def pick(self, sx, sy):
        best, dist = None, 10.0
        for e in self.entities:
            p = e.position()
            px, py = self.to_screen(p[0], p[1])
            d = ((px - sx) ** 2 + (py - sy) ** 2) ** 0.5
            if d < dist:
                best, dist = e, d
        return best

    def on_list(self, _):
        sel = self.listbox.curselection()
        if sel:
            self.select(self.entities[sel[0]])

    def on_press(self, ev):
        ent = self.pick(ev.x, ev.y)
        self.select(ent)
        self.drag = (ev.x, ev.y) if ent is not None else None

    def on_drag(self, ev):
        if self.drag is None or self.selected is None:
            return
        gx0, gy0 = self.to_game(*self.drag)
        gx1, gy1 = self.to_game(ev.x, ev.y)
        self.drag = (ev.x, ev.y)
        self.selected.move_by(gx1 - gx0, gy1 - gy0, 0)
        self.game_preview((gx1 - gx0, gy1 - gy0, 0))
        self.redraw()

    def on_release(self, _):
        if self.drag is not None and self.selected is not None:
            self.after_edit(self.selected, tell=True)
        self.drag = None

    def on_pan_start(self, ev):
        self.pan = (ev.x, ev.y)

    def on_pan(self, ev):
        self.cx -= (ev.x - self.pan[0]) / self.scale
        self.cy += (ev.y - self.pan[1]) / self.scale
        self.pan = (ev.x, ev.y)
        self.redraw()

    def zoom(self, k):
        self.scale *= k
        self.redraw()

    def apply(self):
        if self.selected is None:
            return

        def edit():
            self.selected.set_text(self.line.get())
            return self.history.record()

        try:
            self.stepped(edit)
        except ValueError as err:
            messagebox.showerror("rac-editor", str(err))

    def save(self):
        self.model.save()
        self.saved()

    def saved(self):
        self.root.title(("* " if self.model.changed() else "") + f"rac-editor - {self.model.path}")


def open_rac1(argv):
    """--rac1 <assets> <level> [--mod <dir>] [--game <dir>]: (the document's path, (assets, level, mod dir, game))."""
    import gameplay_model  # noqa: F401 (beside this file; puts tools/cook on the path)
    import rac3_gameplay
    assets, level = argv[2], int(argv[3])
    opts = dict(zip(argv[4::2], argv[5::2]))
    mod = os.path.abspath(opts.get("--mod", os.path.join("rac1-mods", "level%02d-edit" % level)))
    path = os.path.join(os.path.dirname(mod), "level%02d.json" % level)
    if not os.path.exists(path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        doc = rac3_gameplay.to_doc(rac3_gameplay.wad_decompress(rac3_gameplay.rac1_gameplay_packed(assets, level)), level, "rac1")
        with open(path, "w") as f:
            json.dump(doc, f, indent=1)
    return path, (assets, level, mod, opts.get("--game"))


def session_of(path, game, assets, rac1=None):
    """What opens the level in the game: its session, made with the editor's model."""
    import game_session
    if rac1 is not None:
        return lambda model: game_session.GameSession(model, game, rac1[0], rac1[2], level=rac1[1])
    return lambda model: game_session.GameSession(model, game, assets or os.path.join(game, "assets"), game_session.mod_of(path))


def main(argv):
    iso = session = None
    if len(argv) >= 4 and argv[1] == "--rac1":
        path, rac1 = open_rac1(argv)
        root = tk.Tk()
        Editor(root, path, rac1=rac1, session=session_of(path, rac1[3], None, rac1) if rac1[3] else None)
        root.mainloop()
        return 0
    opts = dict(zip(argv[2::2], argv[3::2]))
    if len(argv) < 2 or len(argv) % 2 or set(opts) - {"--iso", "--game", "--assets"} or ("--game" in opts and not argv[1].endswith(".txt")):
        print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
        return 2
    iso = opts.get("--iso")
    if "--game" in opts:
        session = session_of(argv[1], opts["--game"], opts.get("--assets"))
    root = tk.Tk()
    Editor(root, argv[1], iso, session=session)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
