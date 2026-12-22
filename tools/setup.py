# SPDX-License-Identifier: GPL-3.0-or-later
"""The work of the installer (src/installer): from the player's file to the installed game.

Usage: python tools/setup.py check PATH        is a game of this repository there? PATH: a file, a .zip, or a folder
       python tools/setup.py install PATH DIR  build every version that is there, and put the programs into DIR
Prints for the installer: "@found TITLE", "@progress PERCENT TEXT", "@game PROGRAM TITLE"; exit code 3: nothing was found.
DIR/installed.txt names what was put there, for the uninstaller.
"""
import os, shutil, struct, subprocess, sys, tempfile, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build, fetch, games                          # noqa: E402

GAMES = games.GAMES


def title(g):
    twice = sum(x[1] == GAMES[g][1] for x in GAMES.values()) > 1
    return GAMES[g][1] + ' 64bit' + (' (Genesis)' if twice and GAMES[g][0] == 'genesis' else '')


def unzip(path, to):
    """cartridge images are often kept in .zip files"""
    sizes = {x[3] for x in GAMES.values() if x[0] == 'genesis'}
    try:
        with zipfile.ZipFile(path) as z:
            for i, f in enumerate(z.infolist()):
                if f.file_size in sizes:
                    with open(os.path.join(to, '%08x-%d.bin' % (f.CRC, i)), 'wb') as out:
                        out.write(z.read(f))
    except (OSError, RuntimeError, NotImplementedError, zipfile.BadZipFile):
        pass


def look(path, unzipped):
    """{game: its file, or the folder of a DOS game}; unzipped: an empty folder"""
    path = os.path.abspath(path)
    where, low = [path], path.lower()
    if low.endswith('.zip'):
        unzip(path, unzipped)
        where = [unzipped]
    elif low.endswith(('.cue', '.ccd')):                # a CD image's table of contents: the image lies beside it
        d = os.path.dirname(path)
        where = [os.path.join(d, f) for f in os.listdir(d) if f.lower().endswith(games.IMAGES)]
    elif os.path.isdir(path):
        for d, _, files in os.walk(path):
            for f in files:
                if f.lower().endswith('.zip') and os.path.getsize(os.path.join(d, f)) < 64 << 20:
                    unzip(os.path.join(d, f), unzipped)
        where.append(unzipped)
    return games.find(where)


def say(percent, text):
    line = '@progress %d %s' % (percent, text)
    if line != say.last:
        print(line, flush=True)
        say.last = line


say.last = ''


def picture(exe, ico):
    """an icon from the game's own title picture"""
    bmp = ico + '.bmp'
    subprocess.run([exe, '--cover', bmp], timeout=120, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    with open(bmp, 'rb') as f:
        d = f.read()
    os.remove(bmp)
    at, (w, h), bits = struct.unpack_from('<I', d, 10)[0], struct.unpack_from('<ii', d, 18), struct.unpack_from('<H', d, 28)[0]
    step, line, up = bits // 8, (w * bits // 8 + 3) & ~3, h > 0
    h = abs(h)
    side, images = min(w, h), []
    x0, y0 = (w - side) // 2, (h - side) // 2
    for n in (128, 64, 48, 32, 16):
        out = bytearray()
        for y in reversed(range(n)):
            for x in range(n):
                box = [(at + ((h - 1 - v) if up else v) * line + u * step)
                       for v in range(y0 + y * side // n, max(y0 + (y + 1) * side // n, y0 + y * side // n + 1))
                       for u in range(x0 + x * side // n, max(x0 + (x + 1) * side // n, x0 + x * side // n + 1))]
                out += bytes(sum(d[p + c] for p in box) // len(box) for c in range(3)) + b'\xff'
        images.append((n, struct.pack('<IiiHHIIiiII', 40, n, n * 2, 1, 32, 0, 0, 0, 0, 0, 0) + out + bytes((n + 31) // 32 * 4 * n)))
    pos = 6 + 16 * len(images)
    with open(ico, 'wb') as f:
        f.write(struct.pack('<HHH', 0, 1, len(images)))
        for n, i in images:
            f.write(struct.pack('<BBBBHHII', n, n, 0, 0, 1, 32, len(i), pos))
            pos += len(i)
        for _, i in images:
            f.write(i)


def install(found, to):
    dos = any(GAMES[g][0] == 'dos' for g in found)
    fetch.fetch(dos, lambda part, text: say(2 + int(part * 48), text))
    names = ['SDL3.dll', 'LICENSE.txt', 'installed.txt']
    os.makedirs(to, exist_ok=True)
    out = os.path.join(games.ROOT, 'build', 'bin')
    for k, g in enumerate(found):
        a, b = 50 + 45 * k / len(found), 50 + 45 * (k + 1) / len(found)
        say(int(a), 'Translating %s' % title(g))
        build.progress = lambda i, n, a=a, b=b, g=g: say(int(a + (b - a) * (0.1 + 0.85 * i / n)), 'Building %s' % title(g))
        build.build(g, found[g], False)
        path = found[g]
        if GAMES[g][0] == 'genesis':                    # small: the player's file may go away
            path = os.path.join(to, g + '.bin')
            if os.path.abspath(found[g]) != path:
                shutil.copy2(found[g], path)
            names.append(g + '.bin')
        shutil.copy2(os.path.join(out, g + '.exe'), to)
        shutil.copy2(os.path.join(out, 'SDL3.dll'), to)
        with open(os.path.join(to, g + '.rom'), 'w', encoding='utf-8') as f:
            f.write(path + '\n')
        names += [g + '.exe', g + '.rom']
        try:
            picture(os.path.join(to, g + '.exe'), os.path.join(to, g + '.ico'))
            names.append(g + '.ico')
        except (OSError, struct.error, IndexError, subprocess.SubprocessError) as e:
            print('no icon: %s' % e)
    shutil.copy2(os.path.join(games.ROOT, 'LICENSE'), os.path.join(to, 'LICENSE.txt'))
    old = os.path.join(to, 'installed.txt')
    if os.path.exists(old):                             # another version was installed here before
        with open(old, encoding='utf-8') as f:
            names += [n for n in f.read().split('\n') if n and n not in names]
    with open(old, 'w', encoding='utf-8') as f:
        f.write('\n'.join(names) + '\n')
    say(97, 'Finishing')
    for g in GAMES:
        if g + '.exe' in names:
            print('@game %s %s' % (g, title(g)), flush=True)


def main(argv):
    if len(argv) != (2 if argv[:1] == ['check'] else 3) or argv[0] not in ('check', 'install'):
        print(__doc__)
        return 2
    with tempfile.TemporaryDirectory() as unzipped:     # a new folder of our own, gone afterwards
        found = look(argv[1], unzipped)
        if not found:
            return 3
        for g in found:
            print('@found %s' % title(g), flush=True)
        if argv[0] == 'install':
            install(found, os.path.abspath(argv[2]))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
