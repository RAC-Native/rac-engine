#!/usr/bin/env python3
# usage: fold_images.py --out <folder> [--parts <n>] <image folder> ...
#
# fold_levels.py's work for the other form of generated code, a folder an image (decls.h, fn_*.cpp, image.cpp), functions f_<address>(Ctx&),
# one statement an instruction: the functions the images repeat once, and a table an image for what a relink moves.
#   fold/decls.h, fn_<k>.cpp   the bodies. K: the numbers of the image in memory, F its functions, self the function's own address
#   fold/select.cpp            fold_select(image's name), which the game calls where it finds which image is in memory
#   <image>/                   as it was, with the functions only it has; its image.cpp lists the shared ones and has its tables
# Taken from the tables: the immediates of the instructions that make or use an address, every hexadecimal number, the calls in the image. Registers
# are the code's: two functions that differ in one stay two. As there, every function is written again and compared with the one
# read, and one difference is an error.
import argparse
import collections
import glob
import hashlib
import os
import re
import sys

DEF = re.compile(r'^void f_([0-9a-f]{8})\(Ctx& c\) \{\n', re.M)
COMMENT = re.compile(r'[ \t]*//[^\n]*')
IMMEDIATE = r'(?:ADDIU|ADDI|DADDIU|LWC1|SWC1|LQC2|SQC2|LW|LD|LBU|LB|LHU|LH|LWU|LQ|LDL|LDR|LWL|LWR|SW|SD|SB|SH|SQ|SDL|SDR|SWL|SWR)'
TOKEN = re.compile(r'\bcase 0x([0-9a-f]{8})u: goto L_([0-9a-f]{8});|\bL_([0-9a-f]{8})\b|(?<![\w:])f_([0-9a-f]{8})\b|'
                   r'(?<=\bI_)(' + IMMEDIATE + r'\(c, \d+, \d+, )(-?\d+)(?=\))|(-?)\b0x([0-9a-f]{1,8})(u?)\b')
# the same in what is written here
BACK = re.compile(r'\bcase 0x([0-9a-f]+)u: goto L(\d+);|\bL(\d+)\b|\b(s_\w+)\b|\bF\[(\d+)\]|'
                  r'\(self \+ 0x([0-9a-f]+)u\)|static_cast<int32_t>\(K\[(\d+)\]\)|\bK\[(\d+)\]|'
                  r'(?<=\bI_)(' + IMMEDIATE + r'\(c, \d+, \d+, )(-?\d+)(?=\))|(-?)\b0x([0-9a-f]{1,8})(u?)\b|(?<![\w:])f_([0-9a-f]{8})\b')
SWITCH = re.compile(r'switch \((\w+)\) \{(?=\s*case )')


class Function:
    __slots__ = ('image', 'address', 'text', 'shared', 'file')


class Image:
    def __init__(self, folder):
        self.name = os.path.basename(os.path.normpath(folder))
        self.files = {os.path.basename(f): open(f).read() for f in sorted(glob.glob(os.path.join(folder, '*')))}
        self.functions = []
        self.size = sum(map(len, self.files.values()))
        self.space = re.search(r'^namespace (.*)::img_\w+ \{$', self.files['image.cpp'], re.M)[1]
        for n, t in self.files.items():
            if not n.startswith('fn_'):
                continue
            at = DEF.search(t).start()
            for m in DEF.finditer(t):
                if t[at:m.start()].strip():
                    sys.exit('%s/%s: what is this? %r' % (self.name, n, t[at:m.start()][:100]))
                f = Function()
                at = t.index('\n}\n', m.end() - 1) + 3
                f.image, f.address, f.text, f.shared, f.file = self, int(m[1], 16), COMMENT.sub('', t[m.end():at]), None, n
                self.functions.append(f)
            if t[at:].strip() != '}':
                sys.exit('%s/%s: what is this? %r' % (self.name, n, t[at:][:100]))


def skeleton(f):
    """The text with what a relink moves left out, and what was there."""
    labels, values = {}, []

    def take(m):
        case, target, label, fn, op, imm, sign, num, u = m.groups()
        if case is not None:
            if case != target:
                sys.exit('%s: a switch that goes elsewhere at 0x%x' % (f.image.name, f.address))
            values.append(('c', (int(case, 16) - f.address) & 0xffffffff))
            return '\x01C%d;' % labels.setdefault(target, len(labels))
        if label is not None:
            return 'L%d' % labels.setdefault(label, len(labels))
        if fn is not None:
            values.append(('f', int(fn, 16)))
            return '\x01F'
        if imm is not None:
            values.append(('i', int(imm)))
            return op + '\x01I'
        values.append(('n', -int(num, 16) if sign else int(num, 16)))
        return '\x01N' + u

    return TOKEN.sub(take, f.text), values


MARK = re.compile(r'\x01(?:C(\d+);|(F)|(I)|N(u?))')


class Table:
    def __init__(self, images, none):
        self.rows, self.list, self.images, self.none = {}, [], images, none

    def slot(self, row):
        k = tuple(row.get(i.name, self.none) for i in self.images)
        if k not in self.rows:
            self.rows[k] = len(self.list)
            self.list.append(k)
        return self.rows[k]


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--out', required=True)
    p.add_argument('--parts', type=int, default=16)
    p.add_argument('images', nargs='+')
    a = p.parse_args()
    images = [Image(x) for x in a.images]
    space = images[0].space
    groups = {}
    for i in images:
        seen = collections.Counter()
        for f in i.functions:
            sk, values = skeleton(f)
            cases = tuple(v for k, v in values if k == 'c')
            key = hashlib.blake2b((sk + repr(cases)).encode(), digest_size=16).digest()
            seen[key] += 1
            groups.setdefault((key, seen[key]), []).append(f)
    shared = sorted((g for g in groups.values() if len(g) > 1), key=lambda g: (g[0].image.name, g[0].address))
    name = {}  # (image, address) -> what a function is called now
    for g in shared:
        for f in g:
            f.shared = 's_%s_%08x' % (g[0].image.name, g[0].address)
            name[f.image.name, f.address] = f.shared
    total = sum(len(i.functions) for i in images)
    print('functions %d, bodies %d (%d shared, %d in one image)' % (total, len(groups), len(shared), len(groups) - len(shared)))

    K, F = Table(images, 0), Table(images, None)
    written, bodies, counts = {}, [], collections.Counter()
    for g in shared:
        members = [skeleton(f)[1] for f in g]
        sk = skeleton(g[0])[0]
        row = iter(list(zip(*members)))
        use = {'K': False, 'F': False, 'self': False}

        def moved(vs):
            off = {v - f.address for f, v in zip(g, vs)}
            return off.pop() if len(off) == 1 and 0 <= min(off) < 0x40000 else None

        def put(m):
            r = next(row)
            vs = [v[1] for v in r]
            if m[1] is not None:
                use['self'] = True
                return '\x02case 0x%xu: goto L%s;' % (vs[0], m[1])
            if m[2]:
                names = [name.get((f.image.name, v)) for f, v in zip(g, vs)]
                if len(set(names)) == 1 and names[0]:
                    counts['calls to the same function'] += 1
                    return names[0]
                counts['calls through the table'] += 1
                use['F'] = True
                return 'F[%d]' % F.slot({f.image.name: v for f, v in zip(g, vs)})
            if len(set(vs)) == 1:
                counts['numbers the same'] += 1
                return '%d' % vs[0] if m[3] else ('-0x%x' % -vs[0] if vs[0] < 0 else '0x%x' % vs[0]) + m[4]
            if not m[3] and m[4] and moved(vs) is not None:
                use['self'] = True
                counts['addresses of its own code'] += 1
                return '(self + 0x%xu)' % moved(vs)
            use['K'] = True
            counts['numbers from the table'] += 1
            s = 'K[%d]' % K.slot({f.image.name: v & 0xffffffff for f, v in zip(g, vs)})
            return s if m[4] else 'static_cast<int32_t>(%s)' % s

        body = MARK.sub(put, sk)
        body = re.sub(r'switch \((\w+)\) \{(?=\s*\x02)', r'switch (\1 - self) {', body).replace('\x02', '')
        pre = ''
        if use['self']:
            same = len({f.address for f in g}) == 1
            use['K'] = use['K'] or not same
            pre = '    const uint32_t self = %s;\n' % ('0x%xu' % g[0].address if same else 'K[%d]' % K.slot({f.image.name: f.address for f in g}))
        if use['K']:
            pre = '    const uint32_t* const K = g_fold_k;\n' + pre
        if use['F']:
            pre += '    const Fn* const F = g_fold_f;\n'
        written[g[0].shared] = (body, pre)
        bodies.append('// orig: %s\nvoid %s(Ctx& c) {\n%s%s' % (' '.join('%s:0x%x' % (f.image.name, f.address) for f in g[:4]) + (' ..' if len(g) > 4 else ''), g[0].shared, pre, body))

    note = "// generated by the engine's tools/codegen/fold_images.py from the user's disc: not to be committed\n"
    out = {'fold/decls.h': note + '#pragma once\n' + '\n'.join(dict.fromkeys(i for im in images for i in re.findall(r'^#include .*$', im.files['decls.h'], re.M))) + '\nnamespace %s::img_fold {\n' % space +
           'extern const uint32_t* g_fold_k;  // the numbers of the image in memory\nextern const Fn* g_fold_f;        // its functions\n'
           'void fold_register(const char* image, const uint32_t* k, const Fn* f);\nvoid fold_select(const char* image);  // (one that is not folded: nothing to select)\n' +
           ''.join('void %s(Ctx& c);\n' % g[0].shared for g in shared) + '}\n',
           'fold/select.cpp': note + '#include "decls.h"\n#include <cstring>\nnamespace %s::img_fold {\nconst uint32_t* g_fold_k = nullptr;\nconst Fn* g_fold_f = nullptr;\n' % space +
           'namespace {\nstruct Image {\n    const char* name;\n    const uint32_t* k;\n    const Fn* f;\n};\nImage g_images[64];\nint g_count = 0;\n}  // namespace\n'
           'void fold_register(const char* image, const uint32_t* k, const Fn* f) { g_images[g_count++] = {image, k, f}; }\n'
           'void fold_select(const char* image) {\n    for (int i = 0; i < g_count; ++i)\n        if (std::strcmp(g_images[i].name, image) == 0) g_fold_k = g_images[i].k, g_fold_f = g_images[i].f;\n}\n}\n'}
    size, parts = sum(map(len, bodies)) / a.parts, [[]]
    n = 0
    for b in bodies:
        if n > size and len(parts) < a.parts:
            parts.append([])
            n = 0
        parts[-1].append(b)
        n += len(b)
    for i, b in enumerate(parts):
        out['fold/fn_%03d.cpp' % i] = note + '#include "decls.h"\nnamespace %s::img_fold {\n%s}\n' % (space, '\n'.join(b))
    for at, i in enumerate(images):
        call = lambda v: 'img_fold::' + name[i.name, v] if (i.name, v) in name else 'f_%08x' % v
        ren = lambda t: re.sub(r'(?<![\w:])f_([0-9a-f]{8})\b', lambda m: call(int(m[1], 16)), t)
        for n, t in i.files.items():
            if n == 'decls.h':
                gone = {f.address for f in i.functions if f.shared}
                t = re.sub(r'^void f_([0-9a-f]{8})\(Ctx& c\);\n', lambda m: '' if int(m[1], 16) in gone else m[0], t, flags=re.M)
                t = re.sub(r'(^#include (?!.*#include)[^\n]*\n)(?=namespace )', r'\1#include "../fold/decls.h"\n', t, flags=re.M)
            elif n == 'image.cpp':
                t = ren(t)
                k = ', '.join('0x%xu' % r[at] for r in K.list)
                fs = ', '.join('nullptr' if r[at] is None else call(r[at]) for r in F.list)
                wrap = lambda s: re.sub(r'((?:\S+ ){8})', r'\1\n    ', s + ' ')
                tables = 'const uint32_t kNumbers[] = {\n    %s};\nconst Fn kFunctions[] = {\n    %s};\n[[maybe_unused]] const bool k_fold = (img_fold::fold_register("%s", kNumbers, kFunctions), true);\n' % (wrap(k or '0'), wrap(fs or 'nullptr'), i.name)
                at2 = t.index('}  // namespace\n')
                t = t[:at2] + tables + t[at2:]
            elif n.startswith('fn_'):
                own = [f for f in i.functions if f.file == n and not f.shared]
                head = t[:DEF.search(t).start()]
                t = head + '\n'.join('void f_%08x(Ctx& c) {\n%s' % (f.address, ren(f.text)) for f in own) + '}\n'
            out[i.name + '/' + n] = t

    # back: every image's function from the shared body and the tables
    bad = checked = 0
    for g in shared:
        text = re.sub(r'switch \((\w+) - self\) \{(?=\s*case )', r'switch (\1) {', written[g[0].shared][0])
        for f in g:
            at = images.index(f.image)
            mine = {}
            sk, values = skeleton(f)
            want = [name.get((f.image.name, v), v) if k == 'f' else v if k == 'c' else v & 0xffffffff for k, v in values]
            got = []

            def take(m):
                if m[1] is not None:
                    got.append(int(m[1], 16))
                    return '\x01C%s;' % m[2]
                if m[3] is not None:
                    return m[0]
                if m[4] is not None:
                    got.append(m[4])
                    return '\x01F'
                if m[5] is not None:
                    v = F.list[int(m[5])][at]
                    got.append(name.get((f.image.name, v), v))
                    return '\x01F'
                if m[6] is not None:
                    got.append(f.address + int(m[6], 16))
                    return '\x01Nu'
                if m[7] is not None:
                    got.append(K.list[int(m[7])][at])
                    return '\x01S'
                if m[8] is not None:
                    got.append(K.list[int(m[8])][at])
                    return '\x01Nu'
                if m[10] is not None:
                    got.append(int(m[10]) & 0xffffffff)
                    return m[9] + '\x01I'
                if m[12] is not None:
                    got.append((-int(m[12], 16) if m[11] else int(m[12], 16)) & 0xffffffff)
                    return '\x01N' + m[13]
                return m[0]

            t = BACK.sub(take, text)
            t = re.sub(r'(\bI_' + IMMEDIATE + r'\(c, \d+, \d+, )\x01S(?=\))', '\\1\x01I', t).replace('\x01S', '\x01N')
            checked += 1
            if t != sk or got != want:
                bad += 1
                if bad < 4:
                    j = next((n for n, (x, y) in enumerate(zip(t, sk)) if x != y), 0)
                    print('not the same: %s 0x%x' % (f.image.name, f.address), [(x, y) for x, y in zip(got, want) if x != y][:3], repr(t[j - 60:j + 60]), repr(sk[j - 60:j + 60]), file=sys.stderr)
    print('written again %d functions, %d not the same' % (checked, bad))
    if bad:
        return 1
    for n, t in out.items():
        path = os.path.join(a.out, n)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if not os.path.exists(path) or open(path).read() != t:
            with open(path, 'w') as f:
                f.write(t)
    print('numbers %d and functions %d an image; %s' % (len(K.list), len(F.list), ', '.join('%s %d' % x for x in counts.most_common())))
    print('%.0f MB of %.0f' % (sum(map(len, out.values())) / 1e6, sum(i.size for i in images) / 1e6))
    return 0


if __name__ == '__main__':
    sys.exit(main())
