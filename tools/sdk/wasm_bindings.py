#!/usr/bin/env python3
"""The WebAssembly side of rac1's mod SDK, written from its header (docs/modding.md, section 5).

    wasm_bindings.py            writes the files below from sdk/profiles/rac1_mod.h
    wasm_bindings.py --check    1 when they are not what the header gives now
    wasm_bindings.py --list     every service and how it crosses, and those left out with the reason

    sdk/wasm/rac1_wasm_imports.inc        the mod's side: the services as imports, the table `api` points to
    sdk/wasm/host/rac1_wasm_services.inc  the game's side: each import checked, copied and given to the game's own table
    tests/script/rac1_services_test.inc   the test: a stand-in table that tells what each service got, a mod's call of each

A service crosses by its C declaration: numbers as they are; an array, a string or a struct of 4-byte fields copied in before
the game is called and out after it. What the declaration does not say (which pointers may be NULL, which argument counts an
array) is in the tables below, from the header's comments; a pointer they do not settle stops the script.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HEADER = os.path.join(ROOT, "sdk", "profiles", "rac1_mod.h")

# the header says "may be NULL" / "NULL: ..."
NULLABLE = {("collide_line", "hit"), ("object_place", "pos"), ("object_place", "rot"), ("collide_ray", "out"), ("hit_take", "out"),
            ("sfx_play", "pos"), ("weapons_owned", "out"), ("weapon_allow", "items"), ("hero_rail", "out"), ("rail_point", "out"),
            ("rail_point", "dir"), ("rail_info", "name"), ("rail_info", "length"), ("rail_info", "section"), ("checkpoint_at", "name"),
            ("checkpoint_get", "pos"), ("checkpoint_get", "yaw"), ("checkpoint_get", "name"), ("section_enter", "entry"),
            ("section_current", "name"), ("boss_beaten", "name"), ("board_return", "pos"), ("music_track", "name"), ("text_at", "id"),
            ("grind_rail", "head"), ("grind_rail", "loop")}
# an array of another argument's count: (the count's name, elements for each)
COUNTED = {("object_param", "out"): ("cap", 1), ("objects_near", "out"): ("max", 1), ("mobys_near", "out"): ("max", 1),
           ("weapons_owned", "out"): ("max", 1), ("weapon_allow", "items"): ("n", 1), ("rail_info", "name"): ("cap", 1),
           ("path_create", "xyz"): ("n", 3), ("group_create", "mobys"): ("n", 1), ("object_slots", "out"): ("cap", 1),
           ("checkpoint_get", "name"): ("cap", 1), ("section_current", "name"): ("cap", 1), ("board_touching", "out"): ("max", 1),
           ("text_at", "out"): ("cap", 1), ("text_find", "out"): ("cap", 1), ("grind_rail", "pts"): ("max_pts", 4),
           ("level_path", "pts"): ("max_pts", 4)}
# one value written there
SINGLE = {("rail_info", "length"), ("rail_info", "section"), ("checkpoint_get", "yaw"), ("text_at", "id"), ("grind_rail", "loop")}
RAW = "the game's memory by address: what a mod reads and writes there has its typed service"
LEFT_OUT = {"ov": RAW, "sw": RAW, "sh": RAW, "sb": RAW, "swf": RAW, "ee_alloc": RAW + " (its own data is in its own memory)",
            "call_port": "the game's code by address", "mod_path": "a path of the player's disk: a mod has no file access"}
# written by hand on both sides (sdk/wasm/rac1_wasm.c, sdk/wasm/host/rac1_wasm_bridge.cpp)
BY_HAND = {"class_define": "the class's callbacks stay the mod's; the game's side calls them by the class's number",
           "object_state": "in the mod's own memory, made before the class's spawn and freed after its remove",
           "music_track_now": "the name copied into the mod's memory, good until the next call"}

SCALAR = {"int": "i", "int32_t": "i", "uint32_t": "i", "size_t": "i", "float": "f", "uint64_t": "I"}


class Param:
    def __init__(self, svc, text, structs):
        m = re.match(r"^(const )?(\w+)\s*(\*?)\s*(\w+)(?:\[(\d+)\])?$", text.strip())
        if not m:
            raise SystemExit("wasm_bindings: %s: cannot read the argument %r" % (svc, text))
        self.const, self.type, star, self.name, n = bool(m.group(1)), m.group(2), m.group(3), m.group(4), m.group(5)
        self.text, self.null = text.strip(), (svc, self.name) in NULLABLE
        self.n = int(n) if n else None
        key = (svc, self.name)
        if not star and not n:
            self.kind = "value"
            if self.type not in SCALAR:
                raise SystemExit("wasm_bindings: %s: the type %s" % (svc, self.type))
        elif self.type in structs:
            self.kind = "struct"
        elif n:
            self.kind = "array"
        elif key in COUNTED:
            self.kind, (self.count, self.each) = "counted", COUNTED[key]
        elif self.type == "char" and self.const:
            self.kind = "string"
        elif key in SINGLE:
            self.kind, self.n = "array", 1
        else:
            raise SystemExit("wasm_bindings: %s: is `%s` one value or many? (the tables in this file)" % (svc, text))


def services():
    """[(name, its result's type, [Param], None or why it is not generated)], {struct: its fields' count}, the header's ABI"""
    src = open(HEADER).read()
    abi = int(re.search(r"#define RAC1_MOD_ABI (\d+)", src).group(1))
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    structs = {}
    for m in re.finditer(r"typedef struct (\w+) \{(.*?)\} \1;", src, re.S):
        if m.group(1) in ("rac1_api", "rac1_mod"):
            continue
        n = 0
        for f in m.group(2).split(";"):
            f = f.strip()
            if not f:
                continue
            g = re.match(r"^(int32_t|uint32_t|float) (.*)$", f, re.S)
            if not g:
                n = None  # (a pointer in it: not the same on both sides)
                break
            for one in g.group(2).split(","):
                a = re.match(r"^\s*\w+(?:\[(\d+)\])?\s*$", one)
                n += int(a.group(1) or 1)
        if n:
            structs[m.group(1)] = n
    body = re.search(r"typedef struct rac1_api \{(.*?)\} rac1_api;", src, re.S).group(1)
    out, seen = [], set()
    for f in body.split(";"):
        f = " ".join(f.split())
        m = re.match(r"^(.+?)\s*\(\*(\w+)\)\((.*)\)$", f)
        if not m:
            if f and f not in ("uint32_t abi", "uint32_t size", "const uint8_t* ram"):
                raise SystemExit("wasm_bindings: cannot read %r" % f)
            continue
        ret, name, args = m.groups()
        seen.add(name)
        why = LEFT_OUT.get(name) or BY_HAND.get(name)
        params = [] if why or args == "void" else [Param(name, a, structs) for a in args.split(",")]
        if not why and ret != "void" and ret not in SCALAR:
            raise SystemExit("wasm_bindings: %s gives a %s" % (name, ret))
        out.append((name, ret, params, why, args))
    for name in [k[0] for k in list(NULLABLE) + list(COUNTED) + list(SINGLE)] + list(LEFT_OUT) + list(BY_HAND):
        if name not in seen:
            raise SystemExit("wasm_bindings: no service %s in the header" % name)
    return out, structs, abi


HEAD = "/* Written by tools/sdk/wasm_bindings.py from sdk/profiles/rac1_mod.h: do not edit. %s */\n"


def guest(svcs, structs):
    o = [HEAD % "The mod's side: its services as imports."]
    for s, n in sorted(structs.items()):
        o.append('_Static_assert(sizeof(%s) == %d, "the same layout as the game\'s");' % (s, 4 * n))
    for name, ret, params, why, args in svcs:
        if not why:
            o.append("RAC1W_IMPORT(%s) %s w_%s(%s);" % (name, ret, name, args))
    o.append("")
    for name, ret, params, why, args in svcs:
        if name in LEFT_OUT:
            o.append('static %s no_%s(%s) { %sw_refused("%s"); __builtin_unreachable(); }' % (
                ret, name, ", ".join(a.strip() for a in args.split(",")),
                "".join("(void)%s; " % re.search(r"\w+$", a).group(0) for a in args.split(",")), name))
    o += ["", "static void services_fill(rac1_api* t) {"]
    for name, ret, params, why, args in svcs:
        o.append("    t->%s = %s_%s;" % (name, "no" if name in LEFT_OUT else "my" if name in BY_HAND else "w", name))
    return "\n".join(o + ["}", ""])


def host(svcs, structs):
    o = [HEAD % "The game's side: each import checked, copied, given to the game's table."]
    for s, n in sorted(structs.items()):
        o.append('static_assert(sizeof(%s) == %d, "the same layout as the mod\'s");' % (s, 4 * n))
    table = []
    for name, ret, params, why, args in svcs:
        if why:
            continue
        sig = "%s(%s)" % ("v" if ret == "void" else SCALAR[ret], "".join(SCALAR[p.type] if p.kind == "value" else "i" for p in params))
        table.append('    {"%s", "%s", s_%s},' % (name, sig, name))
        o += ["", "void s_%s(Call& c) {" % name, "    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);",
              '    if (!b.begin(c, "%s", b.api->%s != nullptr)) return;' % (name, name)]
        pass_, after = [], []
        values = {p.name: k for k, p in enumerate(params) if p.kind == "value"}
        for k, p in enumerate(params):
            null = "true" if p.null else "false"
            if p.kind == "value":
                pass_.append({"f": "c.f32(%d)", "i": "static_cast<%s>(c.u32(%%d))" % p.type}[SCALAR[p.type]] % k)
                continue
            v = "a%d" % k
            if p.kind == "string":
                o.append("    InString %s(b, c, %d, %s);" % (v, k, null))
            elif p.kind == "struct":
                o.append("    %s<%s> %s(b, c, %d, %s);" % ("InStruct" if p.const else "OutStruct", p.type, v, k, null))
            else:
                count = str(p.n) if p.kind == "array" else "count(c.i32(%d), %d)" % (values[p.count], p.each)
                o.append("    %s<%s> %s(b, c, %d, %s, %s);" % ("InArray" if p.const else "OutArray", p.type, v, k, count, null))
            if not p.const:
                after.append("    %s.give(b, c);" % v)
            pass_.append("%s.get()" % v)
        if len(pass_) > sum(p.kind == "value" for p in params):
            o.append("    if (c.trapped()) return;")
        call = "b.api->%s(%s)" % (name, ", ".join(pass_))
        o.append("    %s%s;" % ("" if ret == "void" else "const %s r = " % ret, call))
        o.append("    if (!b.end(c)) return;")
        o += after
        if ret != "void":
            o.append("    " + {"i": "c.ret_i32(static_cast<std::int32_t>(r));", "f": "c.ret_f32(r);", "I": "c.ret_i64(static_cast<std::int64_t>(r));"}[SCALAR[ret]])
        o.append("}")
    return "\n".join(o + ["", "const struct {", "    const char *name, *signature;", "    rac::script::HostCall fn;", "} kServices[] = {"] + table + ["};", ""])


def test(svcs, structs):
    """The stand-in game's services (C++) and the mod's calls of each (C), both telling what they see as the same words."""
    o = [HEAD % "The test's stand-in services (GAME) and a mod's call of each (MOD).", "#ifdef GAME"]
    for num, (name, ret, params, why, args) in enumerate(svcs):
        if why:
            continue
        o.append("%s g_%s(%s) {" % (ret, name, args))
        o.append('    T t("%s");' % name)
        for p in params:
            if p.kind == "value":
                o.append("    t.value(%s);" % p.name)
            elif p.kind == "string":
                o.append("    t.text(%s);" % p.name)
            elif p.kind == "struct":
                o.append("    t.words(%s, %d);" % (p.name, structs[p.type]))
                if not p.const:
                    o.append("    t.fill_struct(%s, %d);" % (p.name, structs[p.type]))
            else:
                n = str(p.n) if p.kind == "array" else "%d * static_cast<int>(%s)" % (p.each, p.count)
                o.append("    t.%s(%s, %s);" % ("words" if p.const else "fill", p.name, n))
        if ret != "void":
            o.append("    return static_cast<%s>(%s);" % (ret, "%d.5f" % num if ret == "float" else "0x123456789abull + %d" % num if ret == "uint64_t" else 7000 + num))
        o.append("}")
    o += ["void fill_table(rac1_api& t) {"] + ["    t.%s = g_%s;" % (s[0], s[0]) for s in svcs if not s[3]] + ["}", "#endif", "#ifdef MOD"]
    for num, (name, ret, params, why, args) in enumerate(svcs):
        if why:
            continue
        o.append("static void m_%s(int null) {" % name)
        o.append('    (void)null;\n    begin("%s");' % name)
        a = []
        for k, p in enumerate(params):
            seed = num * 16 + k
            if p.kind == "value":
                counts = [q for q in params if q.kind == "counted" and q.count == p.name]
                a.append("5" if counts else "%d.25f" % seed if p.type == "float" else "(%s)%d" % (p.type, 100000 + seed))
                o.append("    value%s(%s);" % ("f" if p.type == "float" else "", a[-1]))
            elif p.kind == "string":
                a.append(('null ? 0 : "%s text %d"' if p.null else '"%s text %d"') % (name, k))
                o.append("    text(%s);" % a[-1])
            else:
                n = structs[p.type] if p.kind == "struct" else p.n if p.kind == "array" else 5 * p.each
                o.append("    static %s v%d[%d]; seed(v%d, sizeof v%d, %d);" % (p.type, k, 1 if p.kind == "struct" else n, k, k, seed))
                if p.kind == "struct":
                    o.append("    v%d->size = sizeof *v%d;" % (k, k))
                a.append(("null ? 0 : v%d" if p.null else "v%d") % k)
                if p.const or p.kind == "struct":
                    o.append("    words(%s, %d, %s);" % (a[-1], n, "4" if p.kind == "struct" else "sizeof v%d[0]" % k))
        call = "api->%s(%s)" % (name, ", ".join(a))
        o.append("    tell();")
        o.append("    %s%s;" % ("" if ret == "void" else "const %s r = " % ret, call))
        for k, p in enumerate(params):
            if p.kind not in ("value", "string") and not p.const:
                n = structs[p.type] if p.kind == "struct" else p.n if p.kind == "array" else 5 * p.each
                o.append("    if (%s) filled(\"%s\", v%d, %d, sizeof v%d[0], %d);" % ("!null" if p.null else "1", name, k, n, k, int(p.kind == "struct")))
        if ret != "void":
            want = "%d.5f" % num if ret == "float" else "0x123456789abull + %d" % num if ret == "uint64_t" else 7000 + num
            o.append("    if (r != (%s)(%s)) wrong(\"%s\", \"its result\");" % (ret, want, name))
        o.append("}")
    o += ["static void (*const kCalls[])(int) = {"] + ["    m_%s," % s[0] for s in svcs if not s[3]] + ["};", "#endif", ""]
    return "\n".join(o)


def main(argv):
    svcs, structs, abi = services()
    made = [s for s in svcs if not s[3]]
    if argv == ["--list"]:
        for name, ret, params, why, args in svcs:
            print("%-20s %s" % (name, ("left out: " if name in LEFT_OUT else "by hand: ") + why if why else
                                ", ".join(p.kind + ("?" if p.null else "") for p in params) or "-"))
        print("ABI %d: %d services; %d generated, %d by hand, %d left out" % (abi, len(svcs), len(made), len(BY_HAND), len(LEFT_OUT)))
        return 0
    if argv not in ([], ["--check"]):
        print(__doc__, file=sys.stderr)
        return 2
    bad = 0
    for path, text in (("sdk/wasm/rac1_wasm_imports.inc", guest(svcs, structs)), ("sdk/wasm/host/rac1_wasm_services.inc", host(svcs, structs)),
                       ("tests/script/rac1_services_test.inc", test(svcs, structs))):
        full = os.path.join(ROOT, path)
        if argv:
            if not os.path.exists(full) or open(full).read() != text:
                print("wasm_bindings: %s is not what the header gives: run tools/sdk/wasm_bindings.py" % path)
                bad = 1
        else:
            with open(full, "w") as f:
                f.write(text)
    print("wasm_bindings: ABI %d, %d services: %d generated, %d by hand, %d left out%s" % (
        abi, len(svcs), len(made), len(BY_HAND), len(LEFT_OUT), "" if not argv else "; the files differ" if bad else "; the files match"))
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
