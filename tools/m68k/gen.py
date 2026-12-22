# SPDX-License-Identifier: GPL-3.0-or-later
"""Static recompiler: a Genesis / Mega Drive cartridge image (MC68000) to C.

Usage: python tools/m68k/gen.py ROM OUT_DIR [--seeds FILE]...

Writes code_NN.c (the program), table.c (its regions) and gen.txt (a summary). The output is made from the user's own
copy of the game at build time; it is never committed to the public repository.

The code is found by following it from the vectors, from tables of jumps the decoder recognises and from addresses
that earlier runs reported (the seeds: the interpreter runs what was not found and writes the address down). It is
split into regions, one C function each; see src/genesis/machine.c for how they are entered and left.
"""
import argparse, hashlib, os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from decoder import Decoder, DecodeError            # noqa: E402
from emit import Emit, GenError, cycles             # noqa: E402

STOP = {'rts', 'rte', 'rtr', 'jmp', 'bra', 'illegal', 'linea', 'linef', 'stop', 'reset', 'trap'}
MARK = '/* Generated from the game by tools/m68k/gen.py. Do not edit, do not publish. */\n'
PER_FILE = 6000


class Rom:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        self.n = len(self.d)

    def r16(self, a):
        if a < 0 or a + 1 >= self.n:
            raise IndexError(a)
        return self.d[a] << 8 | self.d[a + 1]

    def r32(self, a):
        return self.r16(a) << 16 | self.r16(a + 2)


class Analysis:
    def __init__(self, rom):
        self.rom, self.dec = rom, Decoder(rom.r16)
        self.insns, self.cover = {}, {}
        self.entries, self.tables, self.bad = set(), {}, {}

    def ok(self, a):
        return 0x200 <= a < self.rom.n and not a & 1

    def walk(self, start):
        """The instructions reachable from start that are not known yet, or None with the address of a fault."""
        new, cover, entries, work, jumps, fault = {}, {}, {start}, [start], [], None
        while work:
            a = work.pop()
            while a not in self.insns and a not in new:
                if not self.ok(a) or a in self.cover or a in cover:
                    fault = fault or a
                    break
                try:
                    i = self.dec.decode(a)
                    if i.op in ('illegal', 'linea', 'linef', 'reset', 'trap') and i.op != 'trap':
                        raise DecodeError(i.op)
                    for ea in (i.src, i.dst):
                        if ea is not None and i.op not in ('movep',) and ea.kind == 'an' and i.size == 1:
                            raise DecodeError('byte of an address register')
                    if i.dst is not None and i.dst.kind in ('imm', 'pcdisp', 'pcindex') and i.op not in (
                            'btst', 'cmpi', 'link', 'tst'):
                        raise DecodeError('write to a constant')
                    Emit(None, i, _NoRegion).emit()
                except (DecodeError, IndexError, GenError, KeyError, TypeError):
                    fault = fault or a
                    break
                new[a] = i
                for b in range(a + 2, a + i.length, 2):
                    cover[b] = a
                if i.op in ('bra', 'bcc', 'dbcc'):
                    work.append(i.target)
                elif i.op == 'bsr':
                    entries.add(i.target)
                    work.append(i.target)
                elif i.op in ('jsr', 'jmp'):
                    t = i.src.target if i.src.kind == 'pcdisp' else i.src.disp if i.src.kind in ('absw', 'absl') else None
                    if t is None:
                        jumps.append(i)
                    elif self.ok(t):
                        entries.add(t)
                        work.append(t)
                elif i.op == 'pea' and i.src.kind == 'pcdisp':
                    jumps.append(i)
                if i.op in STOP:
                    break
                a = i.end
        return new, cover, entries, jumps, fault

    def add(self, start, strict=False):
        if start in self.insns:
            self.entries.add(start)
            return True
        if not self.ok(start) or start in self.cover:
            return False
        new, cover, entries, jumps, fault = self.walk(start)
        if fault is not None:
            if strict:
                return False
            self.bad[fault] = start
        self.insns.update(new)
        self.cover.update(cover)
        self.entries |= {e for e in entries if e in self.insns}
        for j in jumps:
            self.jump(j)
        return True

    def jump(self, j):
        """Tables behind jmp/jsr table(pc,dn) and behind movea.l table(...),an / jmp (an)."""
        s = j.src
        if j.op == 'pea':
            self.add(s.target, True)
            return
        if s.kind == 'pcindex':
            base = s.target
            # a table of branches, entered at base + dn
            a, n = base, 0
            while n < 256 and self.ok(a):
                w = self.rom.r16(a)
                if w == 0x4efa or (w & 0xff00) == 0x6000 or w == 0x4ef9:
                    if not self.add(a, True):
                        break
                    a += {0x4ef9: 6}.get(w, 4 if w in (0x4efa, 0x6000) else 2)
                    n += 1
                else:
                    break
            if n:
                return
            # a table of words relative to it, read by move.w table(pc,dn),dn just before
            for back in range(2, 14, 2):
                p = self.insns.get(j.addr - back)
                if p and p.op == 'move' and p.src.kind == 'pcindex' and p.size == 2:
                    self.words(p.src.target, base)
                    return
            self.add(base, True)
        elif s.kind in ('ind', 'disp'):
            # movea.l table(pc,dn),an or lea table,ax / movea.l (ax,dn),an shortly before
            for back in range(2, 24, 2):
                p = self.insns.get(j.addr - back)
                if not p or p.src is None:
                    continue
                if p.op == 'movea' and p.size == 4 and p.src.kind == 'pcindex':
                    self.longs(p.src.target)
                    return
                if p.op == 'lea' and p.src.kind in ('pcdisp', 'absl'):
                    t = p.src.target if p.src.kind == 'pcdisp' else p.src.disp
                    if self.ok(t):
                        self.longs(t)
                    return

    def words(self, table, base):
        if table in self.tables:
            return
        self.tables[table] = 2
        end, a = table + 1024, table
        while a < end and a + 2 <= self.rom.n and a not in self.insns:
            v = self.rom.r16(a)
            t = base + (v - 0x10000 if v & 0x8000 else v)
            if t > a:
                end = min(end, t)
            if not self.add(t, True):
                break
            a += 2

    def longs(self, table):
        if table in self.tables:
            return
        self.tables[table] = 4
        a = table
        while a < table + 4096 and a + 4 <= self.rom.n and a not in self.insns:
            t = self.rom.r32(a)
            if t and not self.add(t, True):
                break
            a += 4


class _NoRegion:
    addrs = ()


class Region:
    def __init__(self, start):
        self.start, self.insns, self.addrs = start, [], set()


def regions(an):
    out, cur = [], None
    for a in sorted(an.insns):
        i = an.insns[a]
        if cur is None or a in an.entries or len(cur.insns) >= 3000 or a - cur.insns[-1].end > 64:
            cur = Region(a)
            out.append(cur)
        cur.insns.append(i)
        cur.addrs.add(a)
    return out


def polled(rg):
    """The instructions of short loops without a counter. Such a loop may wait for an interrupt handler to change
    memory, so an interrupt must be possible before each of its instructions, not only at its head (Desert Strike's
    frame loop clears a flag, tests it and repeats: taken at the head only, the interrupt's flag is always lost)."""
    at = {i.addr: k for k, i in enumerate(rg.insns)}
    out = set()
    for k, i in enumerate(rg.insns):
        if i.op in ('bcc', 'bra') and i.target <= i.addr and i.target in at and k - at[i.target] < 10:
            out.update(x.addr for x in rg.insns[at[i.target]:k + 1])
    return out


def changes_sr(i):
    return i.dst is not None and i.dst.kind == 'sr'


def write_region(f, rg, insns):
    poll = polled(rg)
    f.write('static void R_%06x(void)\n{\n    switch (M.pc) {\n' % rg.start)
    for i in rg.insns:
        f.write('    case 0x%xu: goto L_%06x;\n' % (i.addr, i.addr))
    f.write('    default: rt_bad_pc(); return;\n    }\n')
    for k, i in enumerate(rg.insns):
        body = Emit(None, i, rg).emit()
        f.write('L_%06x: /* %s */\n    { ' % (i.addr, i))
        if i.addr in poll:
            f.write('if (M.cyc >= M.ev) { M.pc = 0x%xu; return; } ' % i.addr)
        f.write('M.cyc += %d;\n' % cycles(i))
        f.writelines('        %s\n' % line for line in body)
        f.write('    }\n')
        if changes_sr(i):                           # a lower mask: a waiting interrupt is taken now
            f.write('    M.pc = 0x%xu; return;\n' % i.end)
            continue
        nxt = rg.insns[k + 1].addr if k + 1 < len(rg.insns) else None
        if i.op not in STOP and nxt != i.end:
            f.write('    M.pc = 0x%xu; return;\n' % i.end)
    f.write('}\n\n')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('rom')
    ap.add_argument('out')
    ap.add_argument('--seeds', action='append', default=[])
    arg = ap.parse_args()
    rom = Rom(arg.rom)
    an = Analysis(rom)
    for v in range(1, 64):
        t = rom.r32(4 * v)
        if t < rom.n:
            an.add(t, v != 1)
    seeds = []
    for p in arg.seeds:
        if os.path.exists(p):
            seeds += [int(l.split()[0], 16) for l in open(p) if l.strip() and l[0] != '#']
    for s in seeds:
        an.add(s)
        an.entries.add(s) if s in an.insns else None
    rgs = regions(an)
    os.makedirs(arg.out, exist_ok=True)
    for n in os.listdir(arg.out):
        if n.startswith('code_') and n.endswith('.c'):
            os.remove(os.path.join(arg.out, n))
    nfile, count, f = 0, PER_FILE, None
    for rg in rgs:
        if count >= PER_FILE:
            if f:
                f.close()
            f = open(os.path.join(arg.out, 'code_%02d.c' % nfile), 'w', newline='\n')
            f.write(MARK + '#include "cpu.h"\n')
            nfile += 1
            count = 0
            first = rg
        write_region(f, rg, an.insns)
        f.write('void (*const P_%06x)(void) = R_%06x;\n\n' % (rg.start, rg.start))
        count += len(rg.insns)
    f.close()
    with open(os.path.join(arg.out, 'table.c'), 'w', newline='\n') as f:
        f.write(MARK + '#include "cpu.h"\n')
        for rg in rgs:
            f.write('extern void (*const P_%06x)(void);\n' % rg.start)
        f.write('const RtRegion rt_regions[] = {\n')
        pos = 0
        for rg in rgs:
            f.write('    {&P_%06x, %d, %d},\n' % (rg.start, pos, len(rg.insns)))
            pos += len(rg.insns)
        f.write('};\nconst unsigned rt_region_count = %d;\nconst uint32_t rt_insns[] = {\n' % len(rgs))
        for rg in rgs:
            f.write('    ' + ','.join('0x%x' % i.addr for i in rg.insns) + ',\n')
        f.write('};\nconst char rt_rom_sha1[] = "%s";\nconst unsigned rt_rom_size = %d;\n'
                % (hashlib.sha1(rom.d).hexdigest(), rom.n))
    msg = '%d instructions, %d regions, %d tables, %d files, %d faults' % (
        len(an.insns), len(rgs), len(an.tables), nfile, len(an.bad))
    with open(os.path.join(arg.out, 'gen.txt'), 'w') as f:
        f.write(msg + '\n' + ''.join('fault %06x from %06x\n' % x for x in sorted(an.bad.items())))
    print(msg)


if __name__ == '__main__':
    main()
