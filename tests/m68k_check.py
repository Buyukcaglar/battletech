# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the recompiler's C against Musashi, instruction by instruction.

Usage: python tests/m68k_check.py [--rounds N]

Takes every form of instruction (opcode word, with its extension words) that the available cartridges use, generates
C for it as tools/m68k/gen.py does, and runs both that and the interpreter from the same random states. Registers,
condition codes and the RAM must agree. Flow instructions are compared by their new PC.
"""
import argparse, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, 'tools'), os.path.join(ROOT, 'tools', 'm68k')]
import build, games                                  # noqa: E402
from decoder import Decoder                          # noqa: E402
from emit import Emit                                # noqa: E402
from gen import Analysis, Rom                        # noqa: E402

SKIP = {'trap', 'illegal', 'linea', 'linef', 'stop', 'reset', 'rte'}


class NoRegion:
    addrs = ()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rounds', type=int, default=200)
    rounds = ap.parse_args().rounds
    forms = {}
    for g, path in sorted(games.find([os.path.join(ROOT, 'games'), os.path.join(ROOT, '_references')]).items()):
        if games.GAMES[g][0] != 'genesis':
            continue
        rom = Rom(path)
        an = Analysis(rom)
        an.add(rom.r32(4))
        seeds = os.path.join(ROOT, 'tools', 'm68k', 'seeds', g + '.txt')
        if os.path.exists(seeds):
            for l in open(seeds):
                an.add(int(l, 16))
        for i in an.insns.values():
            if i.op in SKIP or any(e is not None and e.kind == 'sr' for e in (i.src, i.dst)):
                continue
            words = tuple(rom.r16(a) for a in range(i.addr, i.end, 2))
            # the same opcode with other displacements is the same form: three samples of each are enough
            k = forms.setdefault(words[0], {})
            if len(k) < 3:
                k.setdefault(words)
    tests = [w for k in sorted(forms) for w in forms[k]]
    out = os.path.join(ROOT, 'build', 'tests')
    os.makedirs(out, exist_ok=True)
    src = os.path.join(out, 'm68k_cases.c')
    with open(src, 'w', newline='\n') as f:
        f.write('/* Generated from the game by tests/m68k_check.py. Do not publish. */\n#include "cpu.h"\n')
        for n, words in enumerate(tests):
            i = Decoder(lambda a, w=words: w[(a - 0x1000) // 2]).decode(0x1000)
            f.write('/* %s */ static void T%d(void) {\n M.pc = 0x%xu;\n' % (i, n, i.end))
            f.writelines(' %s\n' % l for l in Emit(None, i, NoRegion).emit())
            f.write('}\n')
        f.write('typedef struct { void (*fn)(void); const char *text; int n; uint16_t w[5]; } Case;\n')
        f.write('const Case cases[] = {\n')
        for n, words in enumerate(tests):
            i = Decoder(lambda a, w=words: w[(a - 0x1000) // 2]).decode(0x1000)
            f.write(' {T%d, "%s", %d, {%s}},\n' % (n, i, len(words), ','.join('0x%x' % w for w in words)))
        f.write('};\nconst int ncases = %d;\n' % len(tests))
    jobs, inc = build.genesis_jobs()
    jobs = [j for j in jobs if os.path.basename(j[0]) in ('interp.c', 'm68kcpu.c', 'm68kops.c', 'softfloat.c')]
    o = os.path.join(build.B, 'obj', 'tests')
    jobs += [(src, os.path.join(o, 'm68k_cases.o'), ['-O1', '-w'] + inc),
             (os.path.join(ROOT, 'tests', 'm68k_check.c'), os.path.join(o, 'm68k_check.o'), ['-O2', '-w'] + inc)]
    exe = os.path.join(out, 'm68k_check.exe')
    build.run([build.tool('clang'), '-o', exe] + build.compile_all(jobs))
    print('%d opcodes, %d cases, %d rounds each' % (len(forms), len(tests), rounds))
    return subprocess.run([exe, str(rounds)]).returncode


if __name__ == '__main__':
    sys.exit(main())
