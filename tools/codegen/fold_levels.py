#!/usr/bin/env python3
# usage: fold_levels.py --ns <namespace> --out <folder> [--parts <n>] [--math <table>] [--jobs <n>] <level>=<unit.cpp> ...
#
# The levels of these games each have their own copy of the whole engine, linked at their own addresses, and the generated units
# (a game's tools/codegen, one C++ file a level) repeat it: RAC3's 34 units hold 178,546 functions, 10,457 of them different.
# This makes one body of the functions that are the same but for what a relink moves:
#   fold_shared<k>.cpp   the bodies, once. What differs between the levels is read from the table of the level in memory (K its
#                        numbers, F its functions); what is the same in all of them stays written in the code
#   fold_level<n>.cpp    the functions only level n has, its two tables, its registrations with the dispatcher
#   fold.h               the declarations, and fold_select(level), which the game calls where it changes overlay
# Every unit is then written again from the shared bodies and the tables and compared with the one read (labels by their order,
# comments left out): a difference is an error, nothing is kept. With --math (fold_math.py) the shared routines the table names,
# compared like the others, are then written as calls of rac/math.
#
# What a unit is made of (the generators of RAC3 and Deadlocked): definitions from a line at column 0 ending in `{` to a `}` at
# column 0, functions named lv<n>_<address>_tr (the uniform ABI) folded, the others (the few with a signature of their own) left
# in their level's file; only hexadecimal numbers stand for what a relink moves.
#
# --jobs n: the reading of the functions (their skeletons, most of the time) and the check run on n processes, forked from this
# one where the system forks (not on Windows: there, one); the files written are the same whatever n is.
import argparse
import collections
import hashlib
import multiprocessing
import os
import re
import sys

DEF = re.compile(rb'^[A-Za-z][^\n]*\{[ \t]*(?://[^\n]*)?\n', re.M)
TR = re.compile(r'\blv\d+_[0-9a-f]+_tr\b')
COMMENT = re.compile(r'[ \t]*//[^\n]*')
TOKEN = re.compile(r'<0x[0-9a-f]+u?>|\bcase (0x[0-9a-f]+)u: goto L_([0-9a-f]+);|\bL_([0-9a-f]+)\b|\b(lv\d+_[0-9a-f]+_tr)\b|(-?)\b0x([0-9a-f]+)(u?)\b|\bswitch \(([^\n{]*)\) \{|\b([a-z]\w*)\b(?=\()')


class Function:
    __slots__ = ('level', 'name', 'address', 'start', 'end', 'group')

    def __init__(self, level, name, address, start, end):
        self.level, self.name, self.address, self.start, self.end, self.group = level, name, address, start, end, None


class Unit:
    def __init__(self, level, path):
        self.level = level
        self.path = path
        with open(path, 'rb') as f:
            self.data = f.read().replace(b'\r\n', b'\n')  # (a unit written on Windows has CRLF lines)
        self.functions, self.others, self.lines = [], [], []
        at = 0
        self.head = None
        for m in DEF.finditer(self.data):
            if m.start() < at or m.group().startswith(b'namespace'):
                continue
            end = self.data.find(b'\n}', m.end() - 1) + 2
            assert end > 1, (path, m.group())
            if self.head is None:
                self.head = self.data[:m.start()].decode()
            line = m.group().decode()
            t = re.match(r'static TrRet (lv\d+_([0-9a-f]+)_tr)\(', line)
            if t:
                self.functions.append(Function(level, t[1], int(t[2], 16), m.start(), end))
            else:
                self.others.append((m.start(), end))
            at = end
        tail = self.data[at:].decode()
        self.tail = tail[tail.index('\n'):]
        # the registrations: the last definition-like block
        self.registrations = re.findall(r'^    dispatch_register\w*\([^\n]*\);$', self.data[self.others[-1][0]:].decode() if self.others else tail, re.M) or re.findall(r'^    dispatch_register\w*\([^\n]*\);$', tail, re.M)
        # names of its own besides lv..: what its other definitions are called
        self.own = {}
        for s, e in self.others:
            w = re.match(r'[\w: \*]*?\b(\w+)\(', self.data[s:e].decode())
            if w:
                n = w[1]
                self.own[n] = re.sub(r'_l%d(?=_dispatch$|$)' % level, '', n)

    def text(self, f):
        return COMMENT.sub('', self.data[f.start:f.end].decode())


def tokens(unit, f, text):
    """The text with what a relink moves left out, and what was there: ('n', value, unsigned), ('f', name), ('o', name), ('s',)."""
    labels, out, values = {}, [], []
    at = 0
    body = text.index('\n')
    for m in TOKEN.finditer(text, body):
        case, target, label, fn, sign, num, u, sw, word = m.groups()
        if m[0][0] == '<':  # (a template's number: the compiler needs it)
            continue
        r = None
        if case is not None:
            if int(case, 16) != int(target, 16):
                r = None
            else:
                r = '\x01C%d;' % labels.setdefault(target, len(labels))
                values.append(('c', (int(case, 16) - f.address) & 0xffffffff))  # (code before the entry: it wraps, as the switch does)
        elif label is not None:
            r = 'L%d' % labels.setdefault(label, len(labels))
        elif fn is not None:
            r = '\x01F'
            values.append(('f', fn))
        elif num is not None:
            if len(num) <= 8:
                r = '\x01N' + (u or '')
                values.append(('n', -int(num, 16) if sign else int(num, 16)))
        elif sw is not None:
            continue
        elif word in unit.own:
            r = '\x01O' + unit.own[word] + ';'
            values.append(('o', word))
        if r is not None:
            out.append(text[at:m.start()])
            out.append(r)
            at = m.end()
    out.append(text[at:])
    return ''.join(out)[0:], values


def skeleton(unit, f):
    text = unit.text(f)
    sk, values = tokens(unit, f, text)
    line = sk.index('\n')
    return sk[line:], values


MARK = re.compile(r'\x01(?:C(\d+);|(F)|N(u?)|O(\w+);)')


class Table:
    """The levels' numbers (or functions): one slot for each different row."""

    def __init__(self, levels, none):
        self.rows, self.list, self.levels, self.none = {}, [], levels, none

    def slot(self, row):  # {level: value}
        k = tuple(row.get(l, self.none) for l in self.levels)
        if k not in self.rows:
            self.rows[k] = len(self.list)
            self.list.append(k)
        return self.rows[k]


# (--jobs: the forked processes read the units and the tables from this module's globals, set before each pool is made)
_G = {}


def _pool(jobs, groups=None, **state):
    """n processes for _map, or None for one. Forked where the system forks (they see _G as it is); else (Windows) spawned,
    each reading the units again from their files (_spawned): `groups` (the shared groups, as `shared` holds them) and
    `state` are what they need besides. FOLD_START=spawn: spawned anyway (testing)."""
    if jobs <= 1:
        return None
    method = os.environ.get('FOLD_START') or ('fork' if 'fork' in multiprocessing.get_all_start_methods() else 'spawn')
    if method == 'fork':
        return multiprocessing.get_context('fork').Pool(jobs)
    units = _G['units']
    where = {id(f): (l, i) for l, u in units.items() for i, f in enumerate(u.functions)}
    places = [[where[id(f)] for f in g] for g in groups] if groups is not None else None
    return multiprocessing.get_context('spawn').Pool(jobs, _spawned, ({l: u.path for l, u in units.items()}, places, state))


def _spawned(paths, places, state):
    """A spawned process's _G: the units read again, the groups rebuilt from their places, the rest as given."""
    units = {l: Unit(l, p) for l, p in paths.items()}
    _G['units'] = units
    if places is not None:
        _G['shared'] = [[units[l].functions[i] for l, i in g] for g in places]
        for g in _G['shared']:
            n = state.get('name', {}).get(g[0].name)
            for f in g:
                f.group = n
    _G.update(state)


def _map(pool, fn, items, chunk=1):
    """fn over items in their order: on the pool's processes, or here."""
    return pool.imap(fn, items, chunk) if pool is not None else map(fn, items)


def _keys(level):
    """A level's functions' keys (the same functions: the same key), in their order."""
    u = _G['units'][level]
    out = []
    for f in u.functions:
        sk, values = skeleton(u, f)
        cases = tuple(v for k, v in values if k == 'c')
        out.append(hashlib.blake2b((sk + repr(cases)).encode(), digest_size=16).digest())
    return out


def _members(gi):
    """A shared group's skeleton (its first function's) and every member's values."""
    g = _G['shared'][gi]
    units = _G['units']
    members, sk = [], None
    for f in g:
        s, values = skeleton(units[f.level], f)
        if sk is None:
            sk = s
        members.append(values)
    return sk, members


def _check(gi):
    """A shared group's functions written again from the shared body and the tables and compared with their own: (checked,
    bad, the messages of the first differences)."""
    g = _G['shared'][gi]
    units, levels, written, name, K, back_f = (_G[k] for k in ('units', 'levels', 'written', 'name', 'K', 'back_f'))
    bad = checked = 0
    msgs = []
    body = written[g[0].group]
    for f in g:
        i = levels.index(f.level)
        t = body.replace('&*F[', '&F[')
        b = re.search(r'switch \([^\n{]* - (K\[\d+\]|0x[0-9a-f]+u)\) \{', t)
        sk, values = skeleton(units[f.level], f)
        want = []
        for k, v in values:
            want.append(v & 0xffffffff if k == 'n' else name.get(v, v) if k == 'f' else v)
        got = []

        def take(m):
            if m[1] is not None:
                got.append(int(m[1], 16))
                return '\x01C%s;' % m[2]
            if m[3] is not None:
                got.append(K.list[int(m[3])][i] + int(m[4], 16))
                return '\x01Nu'
            if m[5] is not None:
                got.append(K.list[int(m[5])][i])
                return '\x01N'
            if m[6] is not None:
                got.append(K.list[int(m[6])][i])
                return '\x01Nu'
            if m[7] is not None:
                w = re.search(r'&(\w+)', back_f[int(m[8])][f.level])[1]
                got.append(w)
                return '\x01O' + units[f.level].own[w] + ';'
            if m[9] is not None:
                got.append(back_f[int(m[9])][f.level][1:])
                return '\x01F'
            if m[10] is not None:
                got.append(m[10])
                return '\x01F'
            v = int(m[12], 16)
            if len(m[12]) > 8:
                return m[0]
            got.append(-v & 0xffffffff if m[11] else v)
            return '\x01N' + m[13]

        t = re.sub(r'(switch \([^\n{]*) - (?:K\[\d+\]|0x[0-9a-f]+u)\) \{(?=\s*case )', r'\1) {', t)
        t = re.sub(r'(?<!<)(?:\bcase (0x[0-9a-f]+)u: goto L(\d+);|\(K\[(\d+)\] \+ 0x([0-9a-f]+)u\)|static_cast<int32_t>\(K\[(\d+)\]\)|\bK\[(\d+)\]|reinterpret_cast<decltype\(&(\w+)\)>\(F\[(\d+)\]\)|\bF\[(\d+)\]|\b(fn_\d+_[0-9a-f]+_tr|lv\d+_[0-9a-f]+_tr)\b|(-?)\b0x([0-9a-f]+)(u?)\b)', take, t)
        checked += 1
        if t != sk or got != want:
            bad += 1
            if bad < 4:
                msgs.append('not the same: level %d 0x%x %r %r' % (f.level, f.address, [(x, y) for x, y in zip(got, want) if x != y][:3], t == sk))
                if t != sk:
                    j = next((n for n, (x, y) in enumerate(zip(t, sk)) if x != y), 0)
                    msgs.append('%r %r' % (t[j - 60:j + 80], sk[j - 60:j + 80]))
    return checked, bad, msgs


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--ns', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--parts', type=int, default=16)
    p.add_argument('--math')
    p.add_argument('--jobs', type=int, default=1)
    p.add_argument('units', nargs='+')
    a = p.parse_args()
    units = {}
    for u in a.units:
        l, path = u.split('=', 1)
        units[int(l)] = Unit(int(l), path)
    levels = sorted(units)
    math_includes, helpers, maths = '', '', {}
    if a.math:
        import fold_math
        math_includes, helpers, maths = fold_math.read(a.math)
    # the same functions
    groups = {}
    _G['units'] = units
    pool = _pool(a.jobs)
    for l, keys in zip(levels, _map(pool, _keys, levels)):
        seen = collections.Counter()
        for f, key in zip(units[l].functions, keys):
            seen[key] += 1
            groups.setdefault((key, seen[key]), []).append(f)
    if pool is not None:
        pool.close()
    shared = [g for g in groups.values() if len(g) > 1]
    name = {}  # a level's function -> the name its code has here
    for g in shared:
        n = 'fn_%d_%06x_tr' % (g[0].level, g[0].address)
        for f in g:
            name[f.name] = n
            f.group = n
    total = sum(len(units[l].functions) for l in levels)
    print('functions %d, bodies %d (%d shared, %d in one level)' % (total, len(groups), len(shared), len(groups) - len(shared)))

    K, F = Table(levels, 0), Table(levels, 'nullptr')
    os.makedirs(a.out, exist_ok=True)
    head = units[levels[-1]].head
    # every unit's (a level can call a library the last one does not: Deadlocked's front end, its lobby)
    includes = '\n'.join(dict.fromkeys(i for l in reversed(levels) for i in re.findall(r'^#include .*$', units[l].head, re.M)))
    files = [[] for _ in range(a.parts)]
    counts = collections.Counter()
    sharedp = {}  # level -> set of the own functions reached through the table
    written = {}
    # (neighbours together: what calls what is mostly near)
    ordered = sorted(shared, key=lambda g: (g[0].level, g[0].address))
    _G['shared'] = ordered
    pool = _pool(a.jobs, ordered)
    for g, (sk, members) in zip(ordered, _map(pool, _members, range(len(ordered)), 16)):
        rows = list(zip(*members)) if members[0] else []
        uses = {'K': False, 'F': False}
        base = [None]

        def self_slot():
            if base[0] is None:
                base[0] = K.slot({f.level: f.address for f in g}) if len({f.address for f in g}) > 1 else -1
            return '0x%xu' % g[0].address if base[0] < 0 else 'K[%d]' % base[0]

        it = iter(rows)

        def put(m):
            row = next(it)
            if m[1] is not None:
                return '\x02case 0x%xu: goto L%s;' % (row[0][1], m[1])
            if m[2]:
                names = [name.get(v[1], v[1]) for v in row]
                if len(set(names)) == 1:
                    counts['calls to the same function'] += 1
                    return names[0]
                counts['calls through the table'] += 1
                uses['F'] = True
                for f, n in zip(g, names):
                    if n.startswith('lv'):
                        sharedp.setdefault(f.level, set()).add(n)
                return ('*' if sk[m.start() - 1] == '&' else '') + 'F[%d]' % F.slot({f.level: '&' + n for f, n in zip(g, names)})  # (&f: a pointer already)
            if m[4] is not None:
                uses['F'] = True
                counts['calls through the table'] += 1
                first = row[0][1]
                return 'reinterpret_cast<decltype(&%s)>(F[%d])' % (first, F.slot({f.level: 'reinterpret_cast<TrFn>(&%s)' % v[1] for f, v in zip(g, row)}))
            u = m[3]
            vs = [v[1] for v in row]
            if len(set(vs)) == 1:
                counts['numbers the same'] += 1
                return ('-0x%x' % -vs[0] if vs[0] < 0 else '0x%x' % vs[0]) + u
            uses['K'] = True
            off = {v - f.address for f, v in zip(g, vs)}
            if u and len(off) == 1 and 0 <= min(off) < 0x40000:
                counts['addresses of its own code'] += 1
                return '(%s + 0x%xu)' % (self_slot(), off.pop())
            counts['numbers from the table'] += 1
            s = 'K[%d]' % K.slot({f.level: v & 0xffffffff for f, v in zip(g, vs)})
            return s if u else 'static_cast<int32_t>(%s)' % s

        body = MARK.sub(put, sk)
        # a switch over addresses of its own code: over their distance from its start
        if '\x02' in body:
            b = self_slot()
            uses['K'] = uses['K'] or b.startswith('K')
            body = re.sub(r'switch \(([^\n{]*)\) \{(?=\s*\x02)', lambda m: 'switch (%s - %s) {' % (m[1], b), body).replace('\x02', '')
        pre = ''
        if uses['K']:
            pre += '\n    const uint32_t* const K = g_fold_k;'
        if uses['F']:
            pre += '\n    const TrFn* const F = g_fold_f;'
        line = units[g[0].level].text(g[0]).split('\n', 1)[0]
        line = line.replace('static TrRet ' + g[0].name, 'TrRet ' + g[0].group)
        written[g[0].group] = body
        if g[0].level == levels[0] and g[0].address in maths:
            pre, body = '', maths.pop(g[0].address)
            counts['calls of the engine for a body'] += 1
        text = '// orig: %s\n%s%s%s\n' % (' '.join('%d:0x%x' % (f.level, f.address) for f in g[:4]) + (' ..' if len(g) > 4 else ''), line, pre, body)
        files[0].append(text)
    if maths:
        print('--math: not a shared function of level %d: %s' % (levels[0], ' '.join('%x' % x for x in maths)), file=sys.stderr)
        return 1
    # the bodies in order, cut in parts of about the same size
    bodies = files[0]
    size = sum(map(len, bodies)) / a.parts
    parts, at, n = [[]], 0, 0
    for t in bodies:
        if n > size and len(parts) < a.parts:
            parts.append([])
            n = 0
        parts[-1].append(t)
        n += len(t)
    args = re.search(r'static TrRet lv\d+_[0-9a-f]+_tr(\([^\n;]*\));', head)[1]
    out = {}
    decl = ['// The functions the levels share (tools/codegen/fold_levels.py). Do not edit.', '#pragma once', includes, '', 'namespace %s {' % a.ns, 'using namespace eer;',
            'extern const uint32_t* g_fold_k;  // the numbers of the level in memory', 'extern const TrFn* g_fold_f;     // its functions',
            '// Where the game changes overlay (a level that is not folded: its own unit is used, nothing to select)', 'void fold_select(int level);',
            'void fold_register(int level, const uint32_t* k, const TrFn* f);', '']
    decl += ['TrRet %s%s;' % (g[0].group, args) for g in shared]
    for l in levels:  # (the functions with a signature of their own: called through the table as the first level's)
        own = units[l].own
        for m in re.finditer(r'^(?!static)[\w]+ (\w+)\([^\n]*\);', units[l].head, re.M):
            if m[1] in own:
                decl.append(m[0])
    decl += ['}  // namespace ' + a.ns, '']
    out['fold.h'] = '\n'.join(decl)
    top = '// Generated by tools/codegen/fold_levels.py. Do not edit.\n#include "fold.h"\n\nnamespace %s {\n\nusing namespace eer;\n\n' % a.ns
    for i, b in enumerate(parts):
        out['fold_shared%d.cpp' % i] = (top.replace('#include "fold.h"\n', '#include "fold.h"\n' + math_includes) + helpers if a.math else top) + '\n'.join(b) + '\n}  // namespace %s\n' % a.ns
    out['fold_select.cpp'] = top + ('''const uint32_t* g_fold_k = nullptr;
const TrFn* g_fold_f = nullptr;
namespace {
struct Level {
    int level;
    const uint32_t* k;
    const TrFn* f;
};
Level g_levels[128];
int g_count = 0;
}  // namespace
void fold_register(int level, const uint32_t* k, const TrFn* f) { g_levels[g_count++] = {level, k, f}; }
void fold_select(int level) {
    for (int i = 0; i < g_count; ++i)
        if (g_levels[i].level == level) g_fold_k = g_levels[i].k, g_fold_f = g_levels[i].f;
}

}  // namespace %s
''' % a.ns)
    if pool is not None:
        pool.close()
    for i, l in enumerate(levels):
        u = units[l]
        local = []
        ren = lambda t: TR.sub(lambda m: name.get(m[0], m[0]), t)
        singles = [f for f in u.functions if f.group is None]
        local += ['static TrRet %s%s;' % (f.name, args) for f in singles]
        # what the head declares besides the folded ones
        hd = [x for x in re.findall(r'^\w[^\n]*\);[^\n]*$', u.head, re.M) if not TR.search(x.split('(')[0])]
        local += hd
        for s, e in u.others:
            t = ren(u.data[s:e].decode())
            if 'dispatch_register' in t:
                continue
            local.append(t + '\n')
        for f in singles:
            local.append('// orig: 0x%08x\n%s\n' % (f.address, ren(u.text(f))))
        k = ', '.join('0x%xu' % r[i] for r in K.list)
        fs = ',\n    '.join(r[i] for r in F.list)
        reg = [ren(x) for x in u.registrations]
        local.append('static const uint32_t kNumbers[] = {%s};\n' % re.sub(r'((?:\S+ ){12})', r'\1\n    ', k + ' '))
        local.append('static const TrFn kFunctions[] = {\n    %s};\n' % (fs or 'nullptr'))
        local.append('[[maybe_unused]] static const bool k_fold = [] {\n    fold_register(%d, kNumbers, kFunctions);\n%s\n    return true;\n}();\n' % (l, '\n'.join(reg)))
        out['fold_level%d.cpp' % l] = top + '\n'.join(local) + '\n}  // namespace %s\n' % a.ns

    # back: every level's function from the shared body and the tables
    bad = checked = 0
    back_f = [{l: r[i] for i, l in enumerate(levels)} for r in F.list]
    _G.update(shared=shared, levels=levels, written=written, name=name, K=K, back_f=back_f)
    pool = _pool(a.jobs, shared, levels=levels, written=written, name=name, K=K, back_f=back_f)
    for c, b, msgs in _map(pool, _check, range(len(shared)), 16):
        for m in msgs:
            if bad < 4:
                print(m, file=sys.stderr)
        checked += c
        bad += b
    if pool is not None:
        pool.close()
    print('written again %d functions, %d not the same' % (checked, bad))
    if bad:
        return 1
    for n, t in out.items():
        path = os.path.join(a.out, n)
        if not os.path.exists(path) or open(path).read() != t:
            with open(path, 'w') as f:
                f.write(t)
    print('numbers %d and functions %d a level; %s' % (len(K.list), len(F.list), ', '.join('%s %d' % x for x in counts.most_common())))
    print('%.0f MB of %.0f' % (sum(map(len, out.values())) / 1e6, sum(len(u.data) for u in units.values()) / 1e6))
    return 0


if __name__ == '__main__':
    sys.exit(main())
