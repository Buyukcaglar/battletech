# SPDX-License-Identifier: GPL-3.0-or-later
"""Add the cartridge addresses a run had to interpret (build/misses/GAME.txt) to the recompiler's seeds.
Usage: python tools/seeds.py GAME..."""
import os, sys
for g in sys.argv[1:]:
    p = 'tools/m68k/seeds/%s.txt' % g
    os.makedirs(os.path.dirname(p), exist_ok=True)
    old = {l.strip() for l in open(p)} if os.path.exists(p) else set()
    new = {l.strip() for l in open('build/misses/%s.txt' % g)}
    rom = {a for a in new if int(a, 16) < 0x400000}
    if rom - old:
        open(p, 'w', newline='\n').write(''.join(a + '\n' for a in sorted(old | rom)))
    print(g, len(rom - old), 'new,', 'in RAM:', sorted(new - rom))
