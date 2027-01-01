"""Tk front end. File dialogs choose input files and new output locations only."""
import re
import tkinter as tk
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

from painting import LEGEND, NOTE, Painting, Preview, encode, export, preview, save_original
from rac1_textures import PARTS


class Window:
    def __init__(self, root, args, part, worker):
        self.root, self.worker = root, worker
        self.results = {}
        self.paths = {}
        self.character = tk.StringVar(value=args.character)
        self.part = tk.StringVar(value=part)
        self.assets = tk.StringVar(value=str(args.assets.absolute()))
        self.name = tk.StringVar(value=args.name)
        self.author = tk.StringVar(value=args.author)
        self.eyes = tk.StringVar(value=args.eyes)
        self.side = min(280, max(144, (root.winfo_screenwidth()-120)//4))
        root.title("RAC1  ·  Skin maker")
        style = ttk.Style()
        style.configure("Title.TLabel", font=("TkDefaultFont", 16, "bold"))
        style.configure("Caption.TLabel", font=("TkDefaultFont", 10, "bold"))
        frame = ttk.Frame(root, padding=16)
        frame.pack(fill="both", expand=True)
        frame.columnconfigure(0, weight=1)

        def line(row):
            bar = ttk.Frame(frame)
            bar.grid(row=row, column=0, sticky="ew", pady=4)
            return bar

        def button(bar, text, cmd):
            b = ttk.Button(bar, text=text, command=cmd)
            b.pack(side="left", padx=(0, 6))
            return b

        top = line(0)
        ttk.Label(top, text="Skin maker", style="Title.TLabel").pack(side="left", padx=(0, 24))
        for value, label in (("ratchet", "Ratchet"), ("clank", "Clank")):
            ttk.Radiobutton(top, variable=self.character, text=label, value=value,
                            command=self.refresh).pack(side="left", padx=5)
        self.parts = ttk.Combobox(top, state="readonly", textvariable=self.part, width=10)
        self.parts.pack(side="left", padx=12)
        self.parts.bind("<<ComboboxSelected>>", self.refresh)
        button(top, "Save original PNG...", self.save_source)
        bar = line(1)
        button(bar, "Assets folder...", self.choose_assets)
        ttk.Entry(bar, textvariable=self.assets, state="readonly").pack(side="left", fill="x", expand=True)
        bar = line(2)
        button(bar, "Open painting...", self.choose_painting)
        button(bar, "Custom mask...", self.choose_mask)
        button(bar, "Built-in mask", lambda: self.set_mask(None))
        button(bar, "Remove part", self.remove)
        self.files = ttk.Label(bar, width=36)
        self.files.pack(side="left")
        gallery = line(3)
        self.tiles = []
        for i, title in enumerate(("Original", "Your painting", "Recipe", "Difference")):
            gallery.columnconfigure(i, weight=1)
            ttk.Label(gallery, text=title, style="Caption.TLabel").grid(row=0, column=i, pady=5)
            canvas = tk.Canvas(gallery, width=self.side, height=self.side, highlightthickness=0, bg="#192433")
            canvas.grid(row=1, column=i, padx=4)
            self.tiles.append(canvas)
        self.status = ttk.Label(line(4), style="Caption.TLabel")
        self.status.pack(side="left")
        ttk.Label(line(5), text=LEGEND + "\n" + NOTE, wraplength=self.side*4).pack(side="left")
        ttk.Separator(line(6)).pack(fill="x")
        fields = line(7)
        for label, var, width in (("Skin name", self.name, 22), ("Author", self.author, 20),
                                  ("Eyes (optional #RRGGBB)", self.eyes, 10)):
            ttk.Label(fields, text=label).pack(side="left", padx=(0, 6))
            entry = ttk.Entry(fields, textvariable=var, width=width)
            entry.pack(side="left", padx=(0, 15))
        self.eye_field = entry
        self.included = ttk.Label(line(8))
        self.included.pack(side="left")
        bar = line(9)
        self.mod = button(bar, "Save local mod...", lambda: self.save(True))
        self.recipe = button(bar, "Export recipe...", lambda: self.save(False))
        ttk.Label(bar, text="For contributions, share only the recipe folder.").pack(side="left")
        self.refresh()

    def key(self):
        return self.character.get(), self.part.get()

    def choose_assets(self):
        directory = filedialog.askdirectory(title="RAC1 assets folder", mustexist=True)
        if directory:
            self.assets.set(directory)
            self.results.clear()
            self.paths.clear()
            self.refresh()

    def save_source(self):
        character, part = self.key()
        path = filedialog.asksaveasfilename(title="Save a new local copy for painting",
                                           initialfile=f"{character}-{part}.png", defaultextension=".png")
        if path:
            try:
                save_original(self.assets.get(), character, part, path)
            except (OSError, ValueError) as error:
                messagebox.showerror("Save original", str(error))

    def choose_painting(self):
        path = filedialog.askopenfilename(title="Your painted PNG", filetypes=[("PNG", "*.png")])
        if path:
            self.load(path, self.paths.get(self.key(), (None, None))[1])

    def choose_mask(self):
        path = filedialog.askopenfilename(title="Flat region numbers", filetypes=[("PNG", "*.png")])
        if path:
            self.set_mask(path)

    def set_mask(self, path):
        if self.key() in self.paths:
            self.load(self.paths[self.key()][0], path)
        else:
            messagebox.showinfo("Region mask", "Open your painting first.")

    def remove(self):
        self.paths.pop(self.key(), None)
        self.results.pop(self.key(), None)
        self.refresh()

    def load(self, path, mask=None):
        key = self.key()
        self.paths[key] = path, mask
        future = self.worker.submit(preview, self.assets.get(), *key, path, mask)
        self.results[key] = future
        self.refresh()

        def finish():
            if self.results.get(key) is not future:
                return
            if not future.done():
                self.root.after(70, finish)
                return
            try:
                self.results[key] = future.result()
            except Exception as error:
                del self.results[key]
                messagebox.showerror("Preview", f"{key[1]} — {error}")
            self.refresh()
        finish()

    def refresh(self, event=None):
        character, part = self.key()
        choices = list(PARTS[character])
        self.parts.configure(values=choices)
        if part not in choices:
            self.part.set(choices[0])
        self.eye_field.configure(state="normal" if character == "clank" else "disabled")
        path, mask = self.paths.get(self.key(), ("", None))
        self.files.configure(text=f"{Path(path).name[:17]} / {Path(mask).name[:15] if mask else 'Built-in'}" if path else "")
        active = [part for part in choices if (character, part) in self.paths]
        self.included.configure(text="Parts selected for " + character.title() + "   ·   " + (", ".join(active) or "None"))
        selected = [self.results.get((character, part)) for part in active]
        for button, kind in ((self.mod, Painting), (self.recipe, Preview)):
            ready = selected and all(isinstance(item, kind) for item in selected)
            button.configure(state="normal" if ready else "disabled")
        for tile in self.tiles:
            tile.delete("all")
        p = self.results.get(self.key())
        if not isinstance(p, Painting):
            self.status.configure(text="Fitting colours..." if p else "Open a painting to compare it with a recipe.")
            return
        self.status.configure(text=p.summary())
        for tile, (w, h, pixels) in zip(self.tiles, p.pictures().values()):
            image = tk.PhotoImage(data=encode(w, h, pixels))
            step = max(1, (max(w, h) + self.side - 1)//self.side)
            tile.image = image.subsample(step).zoom(max(1, self.side//max(w, h)))
            tile.create_image(self.side//2, self.side//2, image=tile.image)

    def save(self, local):
        character = self.character.get()
        slug = re.sub("[^a-z0-9]+", "-", self.name.get().lower()).strip("-")
        title = "Choose the game's mods folder" if local else "Choose a separate contribution folder"
        parent = filedialog.askdirectory(title=title)
        if not parent:
            return
        dest = Path(parent) / (slug or "my-skin")
        try:
            export(dest, local, character, [v for (c, _), v in self.results.items() if c == character],
                   self.name.get(), self.author.get(), self.eyes.get() if character == "clank" else "")
        except (OSError, ValueError) as error:
            messagebox.showerror("Save skin", str(error))
            return
        help_text = ("Enable in Options > Mods, restart and choose it in Options > Skins." if local
                     else "Check your masks before contributing this folder.")
        messagebox.showinfo("Skin saved", f"{dest}\n\n{help_text}")


def run(args, part):
    root = tk.Tk()
    with ThreadPoolExecutor(max_workers=1) as worker:
        Window(root, args, part, worker)
        root.mainloop()
