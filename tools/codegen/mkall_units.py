# The driver of mkall.py's units, the same in rac3 and Deadlocked (their tools/codegen/gen_mkall.py): a game calls
# main(<its tools/codegen>, <its module of derived units, or None>), and has units, files_of and load after setup of the same two.
# usage: gen_mkall.py list | gen <unit> [--out ROOT] [--no-insn-comments] [--tmp DIR] | sync-skel <unit>
#
# The whole-function transliterations of tools/codegen/mkall.py + mips2cpp.py, generated from the player's game image
# (tools/codegen/image.py) and the unit's committed, hand-written inputs (nothing is read from the generated files):
#   tools/codegen/gen/mkall/<unit>.json   the run: the image, the entries (address:name, each declared in a header of
#                                         src/game/), the helpers' prefix, the stubs, and the files it writes
#   tools/codegen/gen/mkall/<unit>.glue   (optional) the unit's call-site glue (callee address: C++ statement): the calls
#                                         the generator cannot build from a declaration
#   tools/codegen/gen/skel/<path>.skel    each output file with every generated function replaced by a `//@gen <name>`
#                                         line, and the helpers' declarations by a `//@decls` line: the file's head
#                                         (comment, includes), its function order and any hand-written text around them
# `gen` runs the closure and fills the skeletons: every `//@gen` line must be produced by the run and every function of
# the run placed, and no function may hold an `#error` (an instruction the generator does not translate), else it fails,
# naming them. --no-insn-comments: the trailing comments carrying the original instruction (`// lw a1,0xf0(sp)`) are
# left out (tools/codegen/gen_common.py); the `// orig:` lines and the code stay, so the result compiles the same.
import json
import os
import sys
import tempfile

import gen_common

W = SPEC = SKEL = None  # (setup)
derived = None
MARK = '//@gen '
DECLS = '//@decls'


def setup(here, derived_units=None):
    """here: the game's tools/codegen, on sys.path (its mkall.py, gen/mkall, gen/skel). derived_units: units made from others' (rac3's
    levels from level 1's), or None: names() -> [unit]; load(unit) -> its run as a .json's with `_auto`, or None when the unit is not
    one of them; files_of(unit) -> [file], or None; skeleton(unit, run, gen) -> its file's text around `gen`, the `//@gen` lines."""
    global W, SPEC, SKEL, derived
    W = os.path.abspath(os.path.join(here, '..', '..'))
    SPEC = os.path.join(here, 'gen', 'mkall')
    SKEL = os.path.join(here, 'gen', 'skel')
    derived = derived_units


def units():
    """The hand-written units (gen/mkall/<unit>.json), then the derived ones."""
    return sorted(os.path.splitext(f)[0] for f in os.listdir(SPEC) if f.endswith('.json')) + (derived.names() if derived is not None else [])


def load(name):
    p = os.path.join(SPEC, name + '.json')
    if derived is not None and not os.path.exists(p):
        d = derived.load(name)
        if d is not None:
            return d
    d = json.load(open(p))
    d['_glue'] = os.path.join(SPEC, name + '.glue')
    return d


def files_of(name):
    """The files a unit writes (without running it)."""
    if derived is not None and not os.path.exists(os.path.join(SPEC, name + '.json')):
        f = derived.files_of(name)
        if f is not None:
            return f
    return json.load(open(os.path.join(SPEC, name + '.json')))['files']


def skel_path(rel):
    return os.path.join(SKEL, rel[len('src/'):] + '.skel')


def run(name, tmp):
    """{function name: [lines]} in the run's order, and the helpers' declarations."""
    import mkall  # (the game's)
    gen, hdecls, log, reg, headers = mkall.run(load(name), tmp)
    open(os.path.join(tmp, name + '.log'), 'w').write('\n'.join(log) + '\n')
    t = '\n\n'.join(gen)
    L = t.split('\n')
    res = {}
    for s, e, nm in gen_common.blocks(t):
        res[nm] = L[s:e]
    lost = [l.split()[1] for l in log if l[:1] != ' ' and not l.rstrip().endswith(' 0 errors')]
    if lost:  # (a function mips2cpp gave up on before its body: an #error the blocks below would not see)
        sys.exit('%s: not translated: %s (see %s)' % (name, ' '.join(lost[:8]), os.path.join(tmp, name + '.log')))
    bad = [nm for nm, body in res.items() if any(x.lstrip().startswith('#error') for x in body)]
    if bad:
        errs = [x.strip() for nm in bad for x in res[nm] if x.lstrip().startswith('#error')]
        sys.exit('%s: not translated: %s' % (name, ' / '.join(errs[:5])))
    return res, hdecls, reg, headers


def cmd_gen(name, out_root, strip, tmp):
    d = load(name)
    fns, hdecls, reg, headers = run(name, tmp)
    used = set()
    written = []
    for rel in d['files']:
        out = []
        if d.get('_auto'):  # (a derived unit: its skeleton the run's order)
            skel = derived.skeleton(name, d, ''.join('%s%s\n\n' % (MARK, nm) for nm in fns))
        else:
            skel = open(skel_path(rel)).read()
        for l in skel.split('\n'):
            if l.startswith(MARK):
                nm = l[len(MARK):].strip()
                if nm not in fns:
                    sys.exit('%s: %s: the run does not produce %s (remove it from the skeleton or fix the run)' % (name, rel, nm))
                out.extend(fns[nm])
                used.add(nm)
            elif l.strip() == DECLS:
                out.extend(hdecls)
            else:
                out.append(l)
        if rel == d['files'][-1]:  # the dispatcher's registration, at the end of the unit's last file (inside its namespace)
            close = max(i for i, l in enumerate(out) if l.startswith('}  // namespace'))
            out[close:close] = reg + ['']
            if not any(l.startswith('#include <game/dispatch.h>') for l in out):
                first = next(i for i, l in enumerate(out) if l.startswith('#include'))
                out.insert(first, '#include <game/dispatch.h>')
        # the headers of every declared function the unit's code calls (src/game/...: #include <game/...>)
        have = {l.strip() for l in out if l.startswith('#include')}
        first = next(i for i, l in enumerate(out) if l.startswith('#include'))
        for h in reversed(headers):
            inc = '#include <%s>' % h[len('src/'):]
            if inc not in have:
                out.insert(first, inc)
        text = '\n'.join(out)
        if strip:
            text = gen_common.strip_insn_comments(text)
        p = os.path.join(out_root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        gen_common.write_if_changed(p, text)
        written.append(rel)
    extra = [nm for nm in fns if nm not in used]
    if extra:
        sys.exit('%s: the run produces functions no skeleton places: %s (add `%s<name>` lines to a skeleton)' % (name, ' '.join(extra[:12]), MARK))
    return written


def main(here, derived_units=None, argv=None):
    setup(here, derived_units)
    a = sys.argv[1:] if argv is None else argv
    if not a or a[0] == 'list':
        print('\n'.join(units()))
        return
    opt = lambda k, dflt=None: a[a.index(k) + 1] if k in a else dflt
    if a[0] == 'sync-skel':  # a one-file unit's skeleton: its //@gen lines rewritten to the run's functions, in order
        tmp = opt('--tmp') or tempfile.mkdtemp(prefix='gen_mkall_')
        d = load(a[1])
        if len(d['files']) != 1:
            sys.exit('sync-skel: %s writes %d files: place its functions by hand' % (a[1], len(d['files'])))
        fns, _hdecls, _reg, _headers = run(a[1], tmp)
        path = skel_path(d['files'][0])
        lines = open(path).read().split('\n')
        gen_at = [i for i, l in enumerate(lines) if l.startswith(MARK)]
        if gen_at:
            head, tail = lines[:gen_at[0]], lines[gen_at[-1] + 1:]
        else:  # (none yet: before the namespace's closing line)
            close = max(i for i, l in enumerate(lines) if l.startswith('}  // namespace'))
            head, tail = lines[:close] + [''], lines[close:]
        body = []
        for nm in fns:
            body += [MARK + nm, '']
        open(path, 'w').write('\n'.join(head + body[:-1] + tail))
        print('%s: %d functions' % (path, len(fns)))
        return
    if a[0] == 'gen':
        tmp = opt('--tmp') or tempfile.mkdtemp(prefix='gen_mkall_')
        os.makedirs(tmp, exist_ok=True)
        for f in cmd_gen(a[1], opt('--out', os.path.join(W, 'assets', 'generated')), '--no-insn-comments' in a, tmp):
            print(f)

