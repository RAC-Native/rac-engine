# The VU programs a game ports from its own microcode: the tables are the game's (its tools/codegen/gen_world_vu.py: each set's
# address in the core, its length, its hash, its entries), the files written the same for every game. For each VU1 set
# ROOT/src/game/vu/vu1_<name>.cpp (the exact step function, vu2cpp.py) and vu1_<name>_fast.cpp (the fast form, vu2cpp_fast.py), for
# each VU0 one vu0_<name>.cpp and vu0_<name>_fast.cpp, registered by the game's src/game/vu/vu_programs.cpp. The code is translated
# from the player's own disc: it is never in a repository. (rac3's and Deadlocked's drivers, one.)
#
#   SETS = [(name, instructions, fnv1a64 of them, address of the first, [fast form's entries]), ...]
#   VU0_SETS = [(name, [its MPG codes' addresses], first, last, fnv1a64, [entries]), ...]
#   W = vu_sets.Sets(HERE, 'rac3', 'RAC3_', SETS, VU0_SETS, WHAT)
#   files, vu0_set = W.files, W.vu0_set
#   if __name__ == '__main__': W.main()
import os
import sys

HEAD_EXACT = '''// Ported VU1 micro code (tools/codegen/gen_world_vu.py: tools/codegen/vu2cpp.py, instruction by instruction): {what},
// {n} instructions, MPG'd from the core's data at {src:#010x} into micro memory 0x000..{last:#05x} by the frame's chain.
// Each step runs the instruction at the pipeline's pc exactly as the VU interpreter does (runtime/vu/vu_native.h).
#include <game/vu/vu_programs.h>

{includes}#include <runtime/vu/vu_native.h>

namespace {ns} {{

// orig: {src:#010x} (micro 0x000..{last:#05x}: {what})
'''

HEAD_FAST = '''// Ported VU1 micro code, fast form (tools/codegen/gen_world_vu.py: tools/codegen/vu2cpp.py --fast): the same program as
// vu1_{name}.cpp, as basic blocks in one function, the flags kept only where a later instruction (or the caller) can
// read them, the float ops on four lanes at once (runtime/vu/vu_native_fast.h). Observably identical to the exact port
// and to the VU interpreter ({env}VU_SELFCHECK=1 compares it with the interpreter at every start).
#include <game/vu/vu_programs.h>

{includes}#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

namespace {ns} {{

// orig: {src:#010x} (micro 0x000..{last:#05x}: {what})
'''


HEAD_VU0 = '''// Ported VU0 micro code (tools/codegen/gen_world_vu.py: tools/codegen/vu2cpp.py{fast}): micro {first:#05x}..{last:#05x},
// MPG'd from the core's data ({src}). {form}
#include <game/vu/vu_programs.h>

{includes}#include <runtime/vu/vu_native.h>
{fast_inc}
namespace {ns} {{

// orig: {src0:#010x} (VU0 micro {first:#05x}..{last:#05x})
'''


class Sets:
    """here: the game's tools/codegen; ns, env: its namespace and its environment variables' prefix; what: {name: what it draws};
    includes: lines each file has before the VUs' own; tail: VU1's resident tail (its MPG code, first, last, fnv1a64), or None."""

    def __init__(self, here, ns, env, sets, vu0, what, includes='', tail=None):
        self.here, self.ns, self.env, self.sets, self.vu0, self.what, self.includes, self.tail = here, ns, env, sets, vu0, what, includes, tail

    def files(self):
        out = []
        for name in [s[0] for s in self.sets] + (['tail'] if self.tail is not None else []):
            out += ['src/game/vu/vu1_%s.cpp' % name, 'src/game/vu/vu1_%s_fast.cpp' % name]
        for name, *_ in self.vu0:
            out += ['src/game/vu/vu0_%s.cpp' % name, 'src/game/vu/vu0_%s_fast.cpp' % name]
        return out

    @staticmethod
    def vu0_set(img, mpgs, first, last, h):
        import vu_micro
        mem = bytearray(4096)
        for va in mpgs:
            vu_micro.apply_mpg(img, mem, va)
        got = vu_micro.fnv(mem[first * 8:(last + 1) * 8])
        assert got == h, 'VU0 set 0x%x..0x%x: hash %016x, expected %016x' % (first, last, got, h)
        return bytes(mem)

    def main(self, argv=None):
        a = sys.argv[1:] if argv is None else argv
        if '--files' in a:
            print('\n'.join(self.files()))
            return
        if not a or a[0] != 'gen':
            sys.exit('usage: gen_world_vu.py gen [--out ROOT] [--only NAME] | --files')
        import gen_common
        import image
        import vu2cpp
        import vu2cpp_fast
        import vu_micro
        vu2cpp.TGT_MASK = 0x7ff  # (VU1's 2048-instruction micro memory: branch / JR targets wrap)
        root = a[a.index('--out') + 1] if '--out' in a else os.path.join(self.here, '..', '..', 'assets', 'generated')
        only = a[a.index('--only') + 1] if '--only' in a else None
        img = image.image('main')
        out = os.path.join(root, 'src', 'game', 'vu')
        os.makedirs(out, exist_ok=True)
        common = dict(ns=self.ns, env=self.env, includes=self.includes)
        close = '\n\n}  // namespace %s\n' % self.ns
        for name, n, h, src, entries in self.sets:
            if only is not None and name != only:
                continue
            mem = vu_micro.world(img, src - 4, n, h)[:n * 8]  # (the MPG code right before the set's first instruction)
            mem += b'\0' * (16384 - len(mem))
            last = n - 1
            fmt = dict(name=name, n=n, last=last, src=src, what=self.what[name])
            exact = HEAD_EXACT.format(**fmt, **common) + vu2cpp.gen(mem, 0, last, 'vu1_%s_step' % name, [e for e in entries if e < n]) + close
            gen_common.write_if_changed(os.path.join(out, 'vu1_%s.cpp' % name), exact)
            fast = HEAD_FAST.format(**fmt, **common) + vu2cpp_fast.gen_fast(mem, 0, last, 'vu1_%s_fast' % name, [e for e in entries if e < n], 'vu1_%s_step' % name, False, 2048,
                                                                  False, None) + close
            gen_common.write_if_changed(os.path.join(out, 'vu1_%s_fast.cpp' % name), fast)
        if self.tail is not None and (only is None or only == 'tail'):  # (VU1's resident tail 0x7d0..0x7eb, under every set)
            src, first, last, h = self.tail
            mem = bytearray(16384)
            vu_micro.apply_mpg(img, mem, src)
            assert vu_micro.fnv(mem[first * 8:(last + 1) * 8]) == h, 'VU1 tail: hash'
            fmt = dict(name='tail', n=last - first + 1, last=last, src=src + 4, what='the resident tail, from micro 0x7d0')
            gen_common.write_if_changed(os.path.join(out, 'vu1_tail.cpp'),
                                        HEAD_EXACT.format(**fmt, **common) + vu2cpp.gen(bytes(mem), first, last, 'vu1_tail_step') + close)
            gen_common.write_if_changed(os.path.join(out, 'vu1_tail_fast.cpp'),
                                        HEAD_FAST.format(**fmt, **common) + vu2cpp_fast.gen_fast(bytes(mem), first, last, 'vu1_tail_fast', [0x7d0, 0x7d2, 0x7d6], 'vu1_tail_step', False,
                                                                                       2048, False, None) + close)
        for name, mpgs, first, last, h, entries in self.vu0:
            if only is not None and name != only:
                continue
            mem = self.vu0_set(img, mpgs, first, last, h)
            src = ', '.join('MPG %#010x' % m for m in mpgs)
            exact = HEAD_VU0.format(**common, fast='', first=first, last=last, src=src, src0=mpgs[0] + 4, fast_inc='',
                                    form='Each step runs the instruction at the pipeline\'s pc exactly as the VU interpreter does, resumable at any address.')
            exact += vu2cpp.gen(mem, first, last, 'vu0_%s_step' % name, entries) + close
            gen_common.write_if_changed(os.path.join(out, 'vu0_%s.cpp' % name), exact)
            fast = HEAD_VU0.format(**common, fast=' --fast', first=first, last=last, src=src, src0=mpgs[0] + 4, fast_inc='#include <runtime/vu/vu_native_fast.h>\n',
                                   form='The fast form of vu0_%s.cpp: basic blocks, a taken backward jump a stop (the EE looks at VU0 there).' % name)
            fast += vu2cpp_fast.gen_fast(mem, first, last, 'vu0_%s_fast' % name, entries, 'vu0_%s_step' % name, True, 512, False, None) + close
            gen_common.write_if_changed(os.path.join(out, 'vu0_%s_fast.cpp' % name), fast)
