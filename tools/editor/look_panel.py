"""tools/editor/look_panel.py - the editor's Look window: the level's lights, materials, sky and particles, edited with
sliders and seen at once in the game (docs/editor.md, "The look", K3). look_model.py does the edits; Tk and ttk alone.

    p = LookPanel(root, model, mod)      mod: the folder of the mod being edited (the layer written unless another is chosen)
    p.load()                             the game is held on the level: the list read
    p.looked(event)                      the game's {"event": "look_at"}: what is under the point clicked in its window
"""
import tkinter as tk
from tkinter import colorchooser, messagebox, ttk

from look_model import MATERIALS, Entry, num

BG, PANEL, FIELD, TEXT, DIM, ACCENT = "#1c1c22", "#25252d", "#2f2f39", "#e6e6ea", "#9a9aa6", "#4f8cff"
GROUPS = [("Lights", ("light",)), ("Lights on objects", ("emit",)), ("Materials", ("material",)),
          ("Glowing textures", ("emissive",)), ("Sun and sky", ("sun", "sun_rays", "sun_rays_strength", "sky", "rain")),
          ("Particles", ("particles",)), ("Interiors, lamps off", ("interior", "interior_set", "noauto"))]
SWITCHES = {"sun_rays": "Sun rays on this level", "rain": "Rain on puddles and water"}


def style(root):
    s = ttk.Style(root)
    s.theme_use("clam")
    s.configure(".", background=PANEL, foreground=TEXT, fieldbackground=FIELD, bordercolor=PANEL, lightcolor=PANEL, darkcolor=PANEL,
                troughcolor=FIELD, font=("sans-serif", 10))
    s.configure("Treeview", background=BG, fieldbackground=BG, foreground=TEXT, rowheight=24, borderwidth=0)
    s.map("Treeview", background=[("selected", ACCENT)], foreground=[("selected", "#ffffff")])
    s.configure("Treeview.Heading", background=PANEL, foreground=DIM, relief="flat")
    s.configure("TButton", background=FIELD, padding=(10, 5), relief="flat")
    s.map("TButton", background=[("active", "#3b3b48"), ("disabled", PANEL)], foreground=[("disabled", "#5c5c66")])
    s.configure("Accent.TButton", background=ACCENT, foreground="#ffffff")
    s.map("Accent.TButton", background=[("active", "#6a9eff"), ("disabled", PANEL)])
    s.configure("Title.TLabel", font=("sans-serif", 13, "bold"))
    s.configure("Dim.TLabel", foreground=DIM)
    s.configure("TCombobox", arrowcolor=TEXT)
    s.configure("Horizontal.TScale", background=ACCENT, troughcolor=FIELD, gripcount=0, sliderlength=14)
    s.map("Horizontal.TScale", background=[("active", "#6a9eff")])
    s.map("TCombobox", fieldbackground=[("readonly", FIELD)], foreground=[("readonly", TEXT)])
    root.option_add("*TCombobox*Listbox.background", FIELD)
    root.option_add("*TCombobox*Listbox.foreground", TEXT)


def describe(entry):
    """An entry in a few words, for the list."""
    v = entry.values
    if entry.word == "light":
        return "at %s, %s, %s" % tuple(num(round(v[k], 1)) for k in "xyz") + ("" if v["on"] else " (off)")
    if entry.word == "emit":
        return " ".join(entry.head)
    if entry.word == "material":
        return "%s %s, texture %s: %s" % (entry.head[0], entry.head[1], entry.head[3], entry.type)
    if entry.word == "emissive":
        return "%s %s, texture %s" % (entry.head[0], entry.head[1], entry.head[3])
    if entry.word == "sun":
        return "sun: azimuth %s, elevation %s" % (num(v["azimuth"]), num(v["elevation"]))
    return (entry.word.replace("_", " ") + " " + " ".join(entry.tail or [num(x) for x in v.values()])).strip()


class LookPanel:
    def __init__(self, root, model, mod, on_click_mode=None):
        self.model, self.mod = model, mod
        self.on_click_mode = on_click_mode or (lambda on: None)
        self.row = None          # the entry shown (look_model.Row)
        self.point = None        # the last look_at
        self.top = tk.Toplevel(root, background=PANEL)
        self.top.title("Look")
        self.top.geometry("920x720")
        self.top.protocol("WM_DELETE_WINDOW", self.hide)
        style(self.top)
        bar = ttk.Frame(self.top, padding=(12, 10))
        bar.pack(fill=tk.X)
        ttk.Label(bar, text="Edits go to").pack(side=tk.LEFT)
        self.target = ttk.Combobox(bar, state="readonly", width=26)
        self.target.pack(side=tk.LEFT, padx=(8, 16))
        self.target.bind("<<ComboboxSelected>>", lambda e: self.choose_target())
        self.save_button = ttk.Button(bar, text="Save", style="Accent.TButton", command=self.save)
        self.save_button.pack(side=tk.RIGHT)
        ttk.Button(bar, text="Redo", command=lambda: self.step(self.model.redo)).pack(side=tk.RIGHT, padx=6)
        ttk.Button(bar, text="Undo", command=lambda: self.step(self.model.undo)).pack(side=tk.RIGHT)
        self.note = ttk.Label(self.top, style="Dim.TLabel", padding=(12, 0, 12, 8), wraplength=880)
        self.note.pack(side=tk.BOTTOM, fill=tk.X)
        body = ttk.Frame(self.top, padding=(12, 0, 12, 8))
        body.pack(fill=tk.BOTH, expand=True)
        left = ttk.Frame(body)
        left.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        self.tree = ttk.Treeview(left, columns=("from",), selectmode="browse")
        self.tree.heading("#0", text="Entry", anchor="w")
        self.tree.heading("from", text="From", anchor="w")
        self.tree.column("#0", width=350)
        self.tree.column("from", width=110, stretch=False)
        scroll = ttk.Scrollbar(left, command=self.tree.yview)
        self.tree.configure(yscrollcommand=scroll.set)
        scroll.pack(side=tk.RIGHT, fill=tk.Y)
        self.tree.pack(fill=tk.BOTH, expand=True)
        self.tree.bind("<<TreeviewSelect>>", self.on_select)
        self.items = {}
        side = ttk.Frame(body, width=360)
        side.pack(side=tk.RIGHT, fill=tk.Y, padx=(14, 0))
        side.pack_propagate(False)
        self.detail = ttk.Frame(side)
        self.detail.pack(fill=tk.X)
        ttk.Separator(side).pack(fill=tk.X, pady=12)
        self.under = ttk.Frame(side)
        self.under.pack(fill=tk.X)
        self.top.bind("<Control-s>", lambda e: self.save())
        self.top.bind("<Control-z>", lambda e: self.step(self.model.undo))
        self.top.bind("<Control-y>", lambda e: self.step(self.model.redo))
        self.say("Open the game first: the look is edited in its picture.")
        self.show_under()

    # ---- the window ----
    def show(self):
        self.top.deiconify()
        self.top.lift()
        self.on_click_mode(True)

    def hide(self):
        self.top.withdraw()
        self.on_click_mode(False)

    def visible(self):
        return self.top.state() != "withdrawn"

    def say(self, text):
        self.note.configure(text=text)

    def guard(self, what):
        try:
            what()
            return True
        except (ValueError, OSError) as err:
            self.say(str(err))
            return False

    # ---- the list ----
    def load(self):
        def read():
            if self.model.texts:
                self.model.resend()  # (the level loaded again: the edits not saved put back)
            else:
                self.model.refresh()
            if self.mod in self.model.mods and not self.model.target and not self.model.texts:
                self.model.target = self.mod
            self.target["values"] = ["the game's own files"] + self.model.mods
            self.target.set(self.model.target or "the game's own files")
            self.say("Click a surface in the game's window to light it or change its material." if self.model.enhanced
                     else "The game runs with Graphics: Original. Choose Enhanced in its options to see and edit the look.")
        if self.guard(read):
            self.fill()

    def choose_target(self):
        i = self.target.current()
        self.model.target = "" if i <= 0 else self.model.mods[i - 1]
        if i <= 0:
            self.say("Careful: Save will change the files the game ships with.")

    def fill(self, select=None):
        opened = {g: self.tree.item(g, "open") for g in self.tree.get_children()}
        self.tree.delete(*self.tree.get_children())
        self.items = {}
        rows = self.model.rows()
        for name, words in GROUPS:
            mine = [r for r in rows if r.entry.word in words]
            if not mine:
                continue
            self.tree.insert("", "end", iid=name, text="%s  (%d)" % (name, len(mine)), open=opened.get(name, len(mine) < 12))
            for r in mine:
                source = r.mod or ("the game" if r.file == "level" else "every level")
                self.items[self.tree.insert(name, "end", text=describe(r.entry), values=(source,))] = r
        self.save_button.state(["!disabled" if self.model.dirty() else "disabled"])
        self.top.title("Look" + (" *" if self.model.dirty() else ""))
        self.row = None
        if select is not None:
            for item, r in self.items.items():
                if select(r):
                    self.tree.see(item)
                    self.tree.selection_set(item)
                    self.row = r
                    break
        self.show_detail()

    def on_select(self, _):
        chosen = self.tree.selection()
        row = self.items.get(chosen[0]) if chosen else None
        if row is not None and (self.row is None or not row.same_as(self.row)):
            self.row = row
            self.show_detail()

    # ---- the entry's numbers ----
    def show_detail(self):
        for w in self.detail.winfo_children():
            w.destroy()
        row = self.row
        if row is None:
            ttk.Label(self.detail, text="Nothing selected", style="Title.TLabel").pack(anchor="w")
            ttk.Label(self.detail, style="Dim.TLabel", text="Choose an entry on the left, or click in the game.").pack(anchor="w", pady=(4, 0))
            return
        e = row.entry
        ttk.Label(self.detail, text=e.word.replace("_", " ").capitalize(), style="Title.TLabel").pack(anchor="w")
        ttk.Label(self.detail, text=describe(e), style="Dim.TLabel", wraplength=340).pack(anchor="w", pady=(2, 8))
        if e.word == "material":
            line = ttk.Frame(self.detail)
            line.pack(fill=tk.X, pady=2)
            ttk.Label(line, text="type", width=12).pack(side=tk.LEFT)
            box = ttk.Combobox(line, state="readonly", values=sorted(MATERIALS), width=14)
            box.set(e.type)
            box.pack(side=tk.LEFT)
            box.bind("<<ComboboxSelected>>", lambda ev: self.retype(box.get()))
        names = [f[0] for f in e.schema()]
        if "r" in names:
            line = ttk.Frame(self.detail)
            line.pack(fill=tk.X, pady=3)
            ttk.Label(line, text="colour", width=12).pack(side=tk.LEFT)
            top = max(1.0, *(e.values[c] for c in "rgb"))
            rgb = "#%02x%02x%02x" % tuple(round(255 * min(1.0, max(0.0, e.values[c] / top))) for c in "rgb")
            tk.Button(line, background=rgb, activebackground=rgb, relief="flat", width=14, command=lambda: self.colour(rgb, top)).pack(side=tk.LEFT)
        for name, _, lo, hi in e.schema():
            if name in "rgb":
                continue
            if name == "on":
                self.switch("on", bool(e.values["on"]), lambda on: self.change({"on": 1.0 if on else 0.0}))
            else:
                self.slider(name, e.values[name], lo, hi)
        if e.word in SWITCHES:
            self.switch(SWITCHES[e.word], e.tail[:1] != ["off"], lambda on: self.change_tail(["on" if on else "off"]))
        elif e.tail and e.word not in ("light", "emit"):
            entry = tk.Entry(self.detail, background=FIELD, foreground=TEXT, insertbackground=TEXT, relief="flat", highlightthickness=0)
            entry.insert(0, " ".join(e.tail))
            entry.pack(fill=tk.X, pady=6, ipady=4)
            entry.bind("<Return>", lambda ev: self.change_tail(entry.get().split()))
        ttk.Button(self.detail, text="Remove", command=self.remove).pack(anchor="w", pady=(10, 0))

    def switch(self, text, on, then):
        var = tk.BooleanVar(self.top, value=on)
        tk.Checkbutton(self.detail, text=text, variable=var, command=lambda: then(var.get()), background=PANEL, foreground=TEXT,
                       selectcolor=FIELD, activebackground=PANEL, activeforeground=TEXT, highlightthickness=0).pack(anchor="w", pady=3)

    def slider(self, name, value, lo, hi):
        line = ttk.Frame(self.detail)
        line.pack(fill=tk.X, pady=2)
        ttk.Label(line, text=name.replace("_", " "), width=12).pack(side=tk.LEFT)
        box = tk.Entry(line, width=9, background=FIELD, foreground=TEXT, insertbackground=TEXT, relief="flat", highlightthickness=0, justify="right")
        box.insert(0, num(value))
        box.pack(side=tk.RIGHT, ipady=3)
        if lo is None:  # (a place: around where it is)
            lo, hi = value - 10.0, value + 10.0
        var = tk.DoubleVar(self.top, value=value)

        def moved(_):
            box.delete(0, tk.END)
            box.insert(0, num(var.get()))

        def typed(_):
            try:
                self.change({name: float(box.get().replace(",", "."))})
            except ValueError:
                self.say("%s: a number" % name)
        scale = ttk.Scale(line, from_=min(lo, value), to=max(hi, value), variable=var, command=moved)
        scale.pack(side=tk.LEFT, fill=tk.X, expand=True, padx=6)
        scale.bind("<ButtonRelease-1>", lambda ev: self.change({name: round(var.get(), 3)}))
        box.bind("<Return>", typed)

    # ---- the edits ----
    def same_thing(self, entry):
        """Finds, in the list read again, the entry an edit was made on."""
        def is_it(r):
            if entry.key() is not None:
                return r.entry.key() == entry.key()
            return r.entry.word == entry.word and r.entry.head == entry.head and r.entry.place() == entry.place()
        return is_it

    def edit(self, do, entry):
        if self.guard(do):
            self.say("Shown in the game, not saved yet." if not self.model.notes else self.model.notes[-1])
            self.fill(self.same_thing(entry) if entry is not None else None)

    def change(self, values):
        new = Entry(self.row.value)
        new.values.update(values)
        row = self.row
        self.edit(lambda: self.model.set(row, values), new)

    def change_tail(self, tail):
        new = Entry(self.row.value)
        new.tail = tail
        row = self.row
        self.edit(lambda: self.model.set(row, entry=new), new)

    def retype(self, kind):
        old = self.row.entry
        new = Entry("material %s %s" % (" ".join(old.head), kind))
        if kind != "lava" and "glow" in old.values:
            new.values.update(glow=old.values["glow"], glow_threshold=old.values["glow_threshold"])
        row = self.row
        self.edit(lambda: self.model.set(row, entry=new), new)

    def colour(self, rgb, top):
        got = colorchooser.askcolor(rgb, parent=self.top)[0]
        if got is not None:
            self.change({c: round(top * v / 255.0, 3) for c, v in zip("rgb", got)})

    def remove(self):
        row = self.row
        self.edit(lambda: self.model.remove(row), None)

    def step(self, what):
        if self.guard(what):
            self.fill(self.same_thing(self.row.entry) if self.row is not None else None)

    def save(self):
        if not self.model.dirty():
            return
        if not self.model.target and not messagebox.askokcancel("Look", "Write into the files the game ships with?", parent=self.top):
            return
        written = []
        if self.guard(lambda: written.extend(self.model.save())):
            self.fill(self.same_thing(self.row.entry) if self.row is not None else None)
            self.say("Saved: " + ", ".join(written))

    # ---- what is under the point clicked in the game ----
    def looked(self, ev):
        self.point = ev if ev.get("point") else None
        self.show_under()
        s = (ev.get("surface") or {}) if self.point else {}
        if s:  # (a texture with an entry already: shown)
            head = [s["kind"], str(s["class"]), "tex", str(s["tex"])]
            for item, r in self.items.items():
                if r.entry.word in ("material", "emissive") and r.entry.head == head:
                    self.tree.see(item)
                    self.tree.selection_set(item)
                    break

    def show_under(self):
        for w in self.under.winfo_children():
            w.destroy()
        ttk.Label(self.under, text="Under the cursor", style="Title.TLabel").pack(anchor="w")
        p = self.point
        if p is None:
            ttk.Label(self.under, style="Dim.TLabel", text="Click a surface in the game's window.").pack(anchor="w", pady=(4, 0))
            return
        ttk.Label(self.under, style="Dim.TLabel", text="at %s, %s, %s" % tuple(num(round(v, 1)) for v in p["point"])).pack(anchor="w", pady=(2, 6))
        ttk.Button(self.under, text="Add a light here", command=self.add_light).pack(anchor="w", pady=2)
        targets = []
        if p.get("surface"):
            s = p["surface"]
            targets.append(("%s %d, texture %d" % (s["kind"], s["class"], s["tex"]), "%s %d tex %d" % (s["kind"], s["class"], s["tex"]), "level"))
        for o in p.get("objects", []):
            if o["kind"] == "moby":
                for t in o.get("textures", []):
                    targets.append(("moby %d, texture %d" % (o["class"], t), "moby %d tex %d" % (o["class"], t), "level"))
        if targets:
            line = ttk.Frame(self.under)
            line.pack(fill=tk.X, pady=4)
            what = ttk.Combobox(line, state="readonly", values=[t[0] for t in targets], width=22)
            what.current(0)
            what.pack(side=tk.LEFT)
            kind = ttk.Combobox(line, state="readonly", values=["glowing"] + sorted(MATERIALS), width=10)
            kind.set("metal")
            kind.pack(side=tk.LEFT, padx=6)
            ttk.Button(line, text="Tag", command=lambda: self.tag(targets[what.current()], kind.get())).pack(side=tk.LEFT)
        for o in p.get("objects", []):
            ttk.Button(self.under, text="Add a light to every %s %d" % (o["kind"], o["class"]),
                       command=lambda o=o: self.add_emit(o)).pack(anchor="w", pady=2)

    def add_light(self):
        n = self.point["normal"]
        at = [a + 0.6 * b for a, b in zip(self.point["point"], n)]
        line = Entry("light %s 1 0.8 0.55 1 8 0 1" % " ".join(num(v) for v in at))
        self.edit(lambda: self.model.add(line.text()), line)

    def add_emit(self, o):
        joint = o.get("joint")
        off = o["joint_off"] if joint is not None else o["off"]
        line = "emit %s %d %s 1 0.8 0.55 1 8 0 0" % (o["kind"], o["class"], " ".join(num(v) for v in off))
        if joint is not None:
            line += " joint %d" % joint
        self.edit(lambda: self.model.add(line), Entry(line))

    def tag(self, target, kind):
        line = "emissive %s 1 0" % target[1] if kind == "glowing" else "material %s %s" % (target[1], kind)
        self.edit(lambda: self.model.add(line, target[2]), Entry(line))
