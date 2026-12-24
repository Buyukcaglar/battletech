# SPDX-License-Identifier: GPL-3.0-or-later
"""python3 tools/samples.py PROGRAM SAMPLES [NM]: the functions that src/host/sample.h found the program in"""
import bisect, collections, subprocess, sys

names = []
for line in subprocess.run([sys.argv[3] if len(sys.argv) > 3 else 'nm', '-n', sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3 and p[1] in 'tTwW' and not p[2].startswith('$'):
        names.append((int(p[0], 16) & ~1, p[2]))
at = [n[0] for n in names]
count = collections.Counter()
for line in open(sys.argv[2]):
    i = bisect.bisect_right(at, int(line, 16)) - 1
    n = names[i][1] if i >= 0 else '?'
    count['(recompiled blocks)' if n.startswith('b_') else '(68000 regions)' if n[:2] == 'f_' and len(n) == 8 else n] += 1
total = sum(count.values())
print('%d samples' % total)
for n, c in count.most_common(28):
    print('%5.1f%%  %s' % (100 * c / total, n))
