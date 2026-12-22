# SPDX-License-Identifier: GPL-3.0-or-later
"""Write a game's disassembly to build/lst/GAME.txt (callers noted).  Usage: python tools/m68k/lst.py GAME"""
import collections, os, sys
H = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [H, os.path.dirname(H)]
from gen import Analysis, Rom                       # noqa: E402
import games                                        # noqa: E402

g = sys.argv[1]
rom = Rom(games.find([os.path.join(games.ROOT, x) for x in ('games', '_references')])[g])
an = Analysis(rom)
for v in range(1, 64):
    if rom.r32(4 * v) < rom.n:
        an.add(rom.r32(4 * v), v != 1)
for l in open(os.path.join(H, 'seeds', g + '.txt')):
    an.add(int(l, 16))
refs = collections.defaultdict(list)
for i in an.insns.values():
    t = i.target
    if t is None and i.op in ('jsr', 'jmp') and i.src.kind in ('pcdisp', 'absl', 'absw'):
        t = i.src.target if i.src.kind == 'pcdisp' else i.src.disp
    if t is not None:
        refs[t].append((i.op, i.addr))
os.makedirs('build/lst', exist_ok=True)
prev = None
with open('build/lst/%s.txt' % g, 'w') as f:
    for a in sorted(an.insns):
        i = an.insns[a]
        if prev is not None and a != prev:
            f.write('        ; --- %d bytes\n' % (a - prev))
        calls = [x for o, x in refs[a] if o in ('bsr', 'jsr')]
        if calls:
            f.write('\nsub_%06x:   ; %s\n' % (a, ' '.join('%06x' % x for x in sorted(calls)[:12])))
        elif refs[a]:
            f.write('.%06x:\n' % a)
        f.write('  %06x  %s\n' % (a, i))
        prev = i.end
