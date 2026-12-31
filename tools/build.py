# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the games from the user's own files.

Usage: python tools/build.py [GAME]... [--games DIR]... [--headless]

Looks for the known game files below games/ and _references/ (and every --games DIR), recompiles each to C under
build/gen/ and compiles it. Needs what tools/fetch.py puts into tools/external/.
"""
import argparse, concurrent.futures, glob, os, shutil, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import games                                        # noqa: E402
from games import ROOT                              # noqa: E402

EXT = os.path.join(ROOT, 'tools', 'external')
B = os.path.join(ROOT, 'build')
GEN = os.path.join(B, 'gen')                         # the recompiled games: the same C for every system
TP = os.path.join(ROOT, 'third_party')
EXTRA = os.environ.get('STRIKE_CFLAGS', '').split()    # for tests, as -DREC_PROF
ARCH = []                                           # tools/build_vita.py: flags for another processor
WARN = EXTRA + ['-Wall', '-Wextra', '-Wno-unused-label', '-Wno-unused-variable', '-Wno-unused-but-set-variable']


progress = None                                     # tools/setup.py: a function(done, all) for each compiled file


def tool(name):
    name = 'clang' if name == 'host' else name       # a program for this computer
    hit = glob.glob(os.path.join(EXT, 'llvm-mingw-*', 'bin', name + '.exe'))
    if not hit:
        sys.exit('the compiler is missing: run python tools/fetch.py')
    return sorted(hit)[-1]


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.stdout.strip() or r.stderr.strip():
        print((r.stdout + r.stderr).strip()[:6000])
    if r.returncode:
        sys.exit('failed: ' + ' '.join(cmd)[:400])


def deps_changed(obj, src, flags):
    stamp = obj + '.cmd'
    if not os.path.exists(obj) or not os.path.exists(stamp) or open(stamp).read() != ' '.join(flags):
        return True
    t = os.path.getmtime(obj)
    try:
        text = open(obj + '.d').read().replace('\\\n', ' ').split(': ', 1)[1]
    except (OSError, IndexError):
        return True
    files = [p.replace('\\ ', ' ') for p in text.replace('\\ ', '\0').split()]
    return any(not os.path.exists(p.replace('\0', ' ')) or os.path.getmtime(p.replace('\0', ' ')) > t for p in files)


def compile_all(jobs):
    """jobs: (source, object, flags); compiles what changed, in parallel (STRIKE_JOBS: how many at once)"""
    cc = tool('clang')

    def one(j):
        src, obj, flags = j
        flags = flags + ARCH
        if not deps_changed(obj, src, flags):
            return None
        os.makedirs(os.path.dirname(obj), exist_ok=True)
        r = subprocess.run([cc, '-c', src, '-o', obj, '-MMD', '-MF', obj + '.d'] + flags, capture_output=True, text=True)
        if r.returncode == 0:
            open(obj + '.cmd', 'w').write(' '.join(flags))
        return src, r
    bad = False
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('STRIKE_JOBS') or os.cpu_count())) as ex:
        for i, res in enumerate(ex.map(one, jobs)):
            if progress:
                progress(i + 1, len(jobs))
            if res and (res[1].returncode or res[1].stderr):
                print(res[1].stderr[:4000])
                bad |= res[1].returncode != 0
    if bad:
        sys.exit('compilation failed')
    return [j[1] for j in jobs]


def musashi():
    out = os.path.join(B, 'musashi')
    if not os.path.exists(os.path.join(out, 'm68kops.c')):
        os.makedirs(out, exist_ok=True)
        exe = os.path.join(out, 'm68kmake.exe')
        run([tool('host'), '-w', '-O1', '-o', exe, os.path.join(TP, 'musashi', 'm68kmake.c')])
        subprocess.run([exe, '.', os.path.relpath(os.path.join(TP, 'musashi', 'm68k_in.c'), out)], cwd=out, check=True, capture_output=True)
    return out


def genesis_jobs():
    ops = musashi()
    inc = ['-I' + os.path.join(ROOT, 'src', 'genesis'), '-I' + os.path.join(ROOT, 'src', 'host'), '-I' + os.path.join(TP, 'musashi'), '-I' + ops,
           '-I' + os.path.join(TP, 'nuked-opn2'), '-I' + os.path.join(TP, 'z80')]
    o = os.path.join(B, 'obj', 'genesis')
    jobs = []
    for s in ('genesis/machine', 'genesis/vdp', 'genesis/sound', 'genesis/interp', 'genesis/scene', 'host/view', 'host/state'):
        jobs.append((os.path.join(ROOT, 'src', s + '.c'), os.path.join(o, os.path.basename(s) + '.o'), ['-O2'] + WARN + inc))
    for s in (os.path.join(TP, 'musashi', 'm68kcpu.c'), os.path.join(TP, 'musashi', 'softfloat', 'softfloat.c'),
              os.path.join(ops, 'm68kops.c'), os.path.join(TP, 'nuked-opn2', 'ym3438.c'),
              os.path.join(TP, 'z80', 'z80.c')):
        jobs.append((s, os.path.join(o, os.path.basename(s)[:-2] + '.o'), ['-O2', '-w'] + inc))
    return jobs, inc


def newer(target, sources):
    return not os.path.exists(target) or any(os.path.exists(t) and os.path.getmtime(t) > os.path.getmtime(target) for t in sources)


def genesis_game(game, rom):
    gen = os.path.join(GEN, game)
    seeds = os.path.join(ROOT, 'tools', 'm68k', 'seeds', game + '.txt')
    if newer(os.path.join(gen, 'table.c'), glob.glob(os.path.join(ROOT, 'tools', 'm68k', '*.py')) + [seeds]):
        run([sys.executable, os.path.join(ROOT, 'tools', 'm68k', 'gen.py'), rom, gen, '--seeds', seeds])
    jobs, inc = genesis_jobs()
    o = os.path.join(B, 'obj', game)
    for s in sorted(glob.glob(os.path.join(gen, '*.c'))):
        jobs.append((s, os.path.join(o, os.path.basename(s)[:-2] + '.o'), ['-O1', '-w'] + inc))
    return jobs, inc


MT32 = os.path.join(EXT, 'munt-libmt32emu_2_8_6', 'mt32emu', 'src')
SC55 = os.path.join(EXT, 'Nuked-SC55-0.7.0', 'src')


def write_if_changed(path, text):
    if not os.path.exists(path) or open(path).read() != text:
        with open(path, 'w') as f:
            f.write(text)


def synth_jobs():
    """the Roland synthesizers: Munt's mt32emu and Nuked-SC55, compiled from their sources as their CMake would"""
    if not os.path.isdir(MT32) or not os.path.isdir(SC55):
        sys.exit('the synthesizers are missing: run python tools/fetch.py')
    write_if_changed(os.path.join(MT32, 'config.h'),
                     '#ifndef MT32EMU_CONFIG_H\n#define MT32EMU_CONFIG_H\n#define MT32EMU_VERSION "2.8.6"\n#define MT32EMU_VERSION_MAJOR 2\n'
                     '#define MT32EMU_VERSION_MINOR 8\n#define MT32EMU_VERSION_PATCH 6\n#define MT32EMU_EXPORTS_TYPE 1\n'
                     '#undef MT32EMU_SHARED\n#define MT32EMU_WITH_VERSION_TAGGING 0\n#undef MT32EMU_RUNTIME_VERSION_CHECK\n#endif\n')
    text = open(os.path.join(SC55, 'backend', 'config.h.in')).read()
    for k, v in (('#cmakedefine01 NUKED_ENABLE_ASIO', '#define NUKED_ENABLE_ASIO 0'), ('#cmakedefine01 NUKED_ENABLE_DECODER2', '#define NUKED_ENABLE_DECODER2 1'),
                 ('@CMAKE_PROJECT_VERSION@', '0.7.0'), ('@NUKED_SOURCE@', 'https://github.com/jcmoyer/Nuked-SC55'),
                 ('@CMAKE_PROJECT_VERSION_MAJOR@', '0'), ('@CMAKE_PROJECT_VERSION_MINOR@', '7'), ('@CMAKE_PROJECT_VERSION_PATCH@', '0')):
        text = text.replace(k, v)
    write_if_changed(os.path.join(SC55, 'backend', 'config.h'), text)
    o = os.path.join(B, 'obj', 'synth')
    cxx = ['-O2', '-w', '-std=c++23']
    jobs = []
    for f in ('Analog BReverbModel Display File FileStream LA32FloatWaveGenerator LA32Ramp LA32WaveGenerator MidiStreamParser Part '
              'Partial PartialManager Poly ROMInfo Synth Tables TVA TVF TVP sha1/sha1 SampleRateConverter c_interface/c_interface '
              'srchelper/srctools/src/FIRResampler srchelper/srctools/src/SincResampler srchelper/srctools/src/IIR2xResampler '
              'srchelper/srctools/src/LinearResampler srchelper/srctools/src/ResamplerModel srchelper/InternalResampler').split():
        jobs.append((os.path.join(MT32, f + '.cpp'), os.path.join(o, 'mt32', f.replace('/', '_') + '.o'),
                     cxx + ['-DMT32EMU_WITH_INTERNAL_RESAMPLER', '-I' + MT32, '-I' + os.path.join(MT32, 'srchelper', 'srctools', 'include')]))
    sc = ['-I' + os.path.join(SC55, 'backend'), '-I' + SC55, '-include', 'cstdlib']     # two files use exit() without it
    for f in glob.glob(os.path.join(SC55, 'backend', '*.cpp')) + glob.glob(os.path.join(SC55, 'backend', 'decoder2', '*.cpp')) + \
            [os.path.join(SC55, 'common', 'rom_loader.cpp'), os.path.join(SC55, 'common', 'term_io.cpp')]:
        rel = os.path.relpath(f, SC55)[:-4].replace(os.sep, '_')
        jobs.append((f, os.path.join(o, 'sc55', rel + '.o'), cxx + sc))
    jobs.append((os.path.join(SC55, 'backend', 'sha', 'sha224-256.c'), os.path.join(o, 'sc55', 'sha224-256.o'), ['-O2', '-w']))
    jobs.append((os.path.join(ROOT, 'src', 'dos', 'synth.cpp'), os.path.join(B, 'obj', 'dos', 'synth.o'),
                 ['-O2', '-std=c++23', '-Wall', '-Wextra', '-I' + os.path.join(ROOT, 'src', 'host'), '-I' + MT32, '-isystem', os.path.join(TP, 'tsf')] + sc))
    return jobs


def dos_game(game, path):
    import strike_dat
    name = games.GAMES[game][3]
    gen = os.path.join(GEN, game)
    prog = os.path.join(GEN, game + '.bin')
    seeds = os.path.join(ROOT, 'tools', 'x86', 'seeds', game + '.txt')
    tools = glob.glob(os.path.join(ROOT, 'tools', 'x86', '*.py')) + [seeds]
    if newer(os.path.join(gen, 'table.c'), tools):
        data = games.data_file(path, name)
        for entry, off, _, _ in strike_dat.entries(data):
            if entry == '!':
                os.makedirs(gen, exist_ok=True)
                with open(prog, 'wb') as f:
                    f.write(strike_dat.unpack(data, off)[0])
        run([sys.executable, os.path.join(ROOT, 'tools', 'x86', 'gen.py'), prog, gen, '--seeds', seeds],
            env={**os.environ, 'PYTHONPATH': os.path.join(EXT, 'capstone')})
    inc = ['-I' + os.path.join(ROOT, 'src', 'dos'), '-I' + os.path.join(ROOT, 'src', 'host')]
    o = os.path.join(B, 'obj', game)
    jobs = [(s, os.path.join(o, os.path.basename(s)[:-2] + '.o'), ['-O2', '-w'] + inc) for s in sorted(glob.glob(os.path.join(gen, '*.c')))]
    for s in ('dos/x86', 'dos/rec', 'dos/pc', 'dos/vga', 'dos/files', 'dos/sound', 'dos/dat', 'dos/film', 'dos/scene', 'host/view', 'host/state'):
        jobs.append((os.path.join(ROOT, 'src', s + '.c'), os.path.join(B, 'obj', 'dos', os.path.basename(s) + '.o'),
                     ['-O2', '-Wno-unused-parameter'] + WARN + inc))
    return jobs + synth_jobs(), inc


def font_job(face, name, obj):
    c = os.path.join(B, 'obj', 'host', obj + '.c')
    if not os.path.exists(c):
        os.makedirs(os.path.dirname(c), exist_ok=True)
        with open(os.path.join(TP, 'fonts', 'SourceSans3-%s.ttf' % face), 'rb') as f:
            data = f.read()
        with open(c, 'w') as f:
            f.write('const unsigned char %s[] = {%s};\n' % (name, ','.join(map(str, data))))
    return c, c[:-2] + '.o', ['-O1']


def icon_of(game):
    """assets/GAME.ico (desert.ico for desert-gen, too), else assets/icon.ico, else None"""
    names = [os.path.join(ROOT, 'assets', n + '.ico') for n in (game.split('-')[0], 'icon')]
    return next((f for f in names if os.path.exists(f)), None)


def comment(path, first, last):
    """The part of a source file's comment from the line with `first` to the line with `last`"""
    with open(path, encoding='utf-8') as f:
        lines = f.read().splitlines()
    a = next(i for i, l in enumerate(lines) if first in l)
    b = next(i for i in range(a, len(lines)) if last in lines[i])
    return '\n'.join(l.strip() for l in lines[a:b + 1])


def licences(game, vita=False):
    """The text in the About box: this project's licence, and those of the parts that are compiled in. vita: for the console's package."""
    def read(*path):
        with open(os.path.join(*path), encoding='utf-8', errors='replace') as f:
            return f.read().replace('\f', '').strip()
    title = games.GAMES[game][1]
    ext = lambda name: sorted(glob.glob(os.path.join(EXT, name)))[-1]       # noqa: E731
    parts = [('SDL 3 (https://libsdl.org), zlib license', read(ext('SDL3-3*'), 'LICENSE.txt')),
             ('Source Sans 3, the font, SIL Open Font License', read(TP, 'fonts', 'LICENSE.md')),
             ('stb_truetype (https://github.com/nothings/stb), MIT license',
              comment(os.path.join(TP, 'stb', 'stb_truetype.h'), 'ALTERNATIVE A - MIT License', 'SOFTWARE.'))]
    if games.GAMES[game][0] == 'dos':
        parts += [('TinySoundFont (https://github.com/schellingb/TinySoundFont), MIT license',
                   comment(os.path.join(TP, 'tsf', 'tsf.h'), 'Copyright (C) 2017', 'USE OR OTHER DEALINGS')),
                  ('Nuked-SC55 (https://github.com/jcmoyer/Nuked-SC55) by nukeykt and J.C. Moyer, GNU General Public License', read(ext('Nuked-SC55-*'), 'LICENSE')),
                  ('mt32emu (https://github.com/munt/munt) by Dean Beeler, Jerome Fisher and Sergey V. Mikayev, GNU Lesser General Public License 2.1 or later',
                   read(ext('munt-*'), 'mt32emu', 'COPYING.LESSER.txt'))]
    else:
        parts += [('Musashi, the 68000 processor', 'Copyright 1998-2002 Karl Stenerud. Its terms are in third_party/musashi of this project\'s repository.'),
                  ('Z80 processor', read(TP, 'z80', 'LICENSE')),
                  ('Nuked OPN2, the sound chip, by nukeykt, GNU Lesser General Public License 2.1 or later', read(TP, 'nuked-opn2', 'LICENSE'))]
    if vita and games.GAMES[game][0] != 'dos':
        parts.append(('ymfm, the sound chip on the PS Vita (https://github.com/aaronsgiles/ymfm), BSD 3-clause license', read(TP, 'ymfm', 'LICENSE')))
    text = ('%s is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as '
            'published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. It comes '
            'without any warranty. The license is below.\n\n'
            'The license covers this project\'s own code. %s, its program and its data belong to their owners; this project is not affiliated '
            'with them. %s\n\n'
            'It also contains these parts, whose licenses follow at the end:\n\n%s\n\n\n%s' % (
                title + (' for PS Vita' if vita else ' 64bit'), title, 'It needs your own copy of the game, whose pictures, sounds and texts are not in it%s.' % (', but for the title screen on its icon' if os.path.isdir(os.path.join(ROOT, 'assets', 'titles', game)) else '') if vita else
                'This program was built from your own copy of the game: do not pass it on.', '\n'.join('- ' + n for n, _ in parts), read(ROOT, 'LICENSE')))
    for n, t in parts:
        text += '\n\n\n' + '-' * 60 + '\n' + n + '\n' + '-' * 60 + '\n\n' + t
    return text.replace('\n', '\r\n') + '\r\n'


def icon_object(game):
    """The icon, the texts of the About box, and the manifest: file names are UTF-8 for fopen(), so that folders of any name work."""
    icon = icon_of(game)
    rc, res = (os.path.join(B, 'obj', 'host', 'icon-%s.%s' % (game, e)) for e in ('rc', 'o'))
    os.makedirs(os.path.dirname(rc), exist_ok=True)
    with open(rc, 'w', encoding='utf-8') as f:
        f.write(('1 ICON "%s.ico"\n' % game if icon else '') + '1 24 "app.manifest"\n')
        if game in games.GAMES:                             # not the launcher
            f.write('3 RCDATA "licences-%s.txt"\nSTRINGTABLE\nBEGIN\n 1 "%s"\n 2 "%s"\nEND\n' % (
                game, games.version(game), games.page(game)))
    if game in games.GAMES:
        with open(os.path.join(os.path.dirname(rc), 'licences-%s.txt' % game), 'w', encoding='utf-8', newline='') as f:
            f.write(licences(game))
    shutil.copy2(os.path.join(ROOT, 'src', 'host', 'app.manifest'), os.path.dirname(rc))
    if icon:
        shutil.copy2(icon, os.path.join(os.path.dirname(rc), game + '.ico'))
    run([tool('x86_64-w64-mingw32-windres'), os.path.basename(rc), '-o', os.path.basename(res)], cwd=os.path.dirname(rc))   # no path of its own: it may have any letters
    return [res]


def launcher():
    """strike.exe: starts the games; has nothing of theirs"""
    sdl = sorted(glob.glob(os.path.join(EXT, 'SDL3-3*', 'x86_64-w64-mingw32')))
    if not sdl:
        sys.exit('SDL3 is missing: run python tools/fetch.py')
    src, o = os.path.join(ROOT, 'src'), os.path.join(B, 'obj', 'launcher')
    flags = ['-O2'] + WARN + ['-I' + os.path.join(src, 'host'), '-I' + os.path.join(sdl[-1], 'include'), '-I' + os.path.join(TP, 'stb')]
    jobs = [(os.path.join(src, s + '.c'), os.path.join(o, os.path.basename(s) + '.o'), flags)
            for s in ('launcher/launcher', 'launcher/ui', 'host/input', 'host/options')]
    objs = compile_all(jobs + [font_job('Semibold', 'font_data', 'font'), font_job('Regular', 'font_regular', 'font_regular')])
    out = os.path.join(B, 'bin')
    os.makedirs(out, exist_ok=True)
    exe = os.path.join(out, 'strike.exe')
    run([tool('clang'), '-mwindows', '-o', exe] + objs + icon_object('strike') + ['-L' + os.path.join(sdl[-1], 'lib'), '-lSDL3'])
    shutil.copy2(os.path.join(sdl[-1], 'bin', 'SDL3.dll'), out)
    print(exe)


def build(game, path, headless):
    machine = games.GAMES[game][0]
    jobs, inc = (dos_game if machine == 'dos' else genesis_game)(game, path)
    o = os.path.join(B, 'obj', game)
    os.makedirs(o, exist_ok=True)
    scene = os.path.join(ROOT, 'src', machine, 'scene_%s.c' % game)
    if not os.path.exists(scene):
        scene = os.path.join(ROOT, 'src', machine, 'scene_none.c')
    jobs.append((scene, os.path.join(o, 'scene_game.o'), ['-O2'] + WARN + inc))
    name = os.path.join(o, 'name.c')
    text = 'const char game_title[] = "%s", game_id[] = "%s", game_dos[] = "%s", game_sha1[] = "%s";\n' % (
        games.GAMES[game][1], game, games.GAMES[game][3][:-4] if machine == 'dos' else '', games.GAMES[game][4])
    if not os.path.exists(name) or open(name).read() != text:
        with open(name, 'w') as f:
            f.write(text)
    jobs.append((name, os.path.join(o, 'name.o'), ['-O1']))
    if headless:
        jobs.append((os.path.join(ROOT, 'src', machine, 'headless.c'), os.path.join(o, 'headless.o'), ['-O2'] + WARN + inc))
        objs = compile_all(jobs)
        exe = os.path.join(B, 'bin', game + '_headless.exe')
        os.makedirs(os.path.dirname(exe), exist_ok=True)
        run([tool('clang++'), '-o', exe] + objs + ['-static'])
        print(exe)
        return
    sdl = sorted(glob.glob(os.path.join(EXT, 'SDL3-3*', 'x86_64-w64-mingw32')))
    if not sdl:
        sys.exit('SDL3 is missing: run python tools/fetch.py')
    inc = inc + ['-I' + os.path.join(sdl[-1], 'include')]
    jobs.append(font_job('Semibold', 'font_data', 'font'))
    inc.append('-I' + os.path.join(TP, 'stb'))
    for s in ('video', 'note', 'input', 'options', 'dialog', 'main'):
        jobs.append((os.path.join(ROOT, 'src', 'host', s + '.c'), os.path.join(B, 'obj', 'host', s + '.o'),
                     ['-O2'] + WARN + ['-I' + os.path.join(ROOT, 'src', 'host')] + inc[-2:]))
    s = machine + '_host'
    jobs.append((os.path.join(ROOT, 'src', 'host', s + '.c'), os.path.join(B, 'obj', 'host', s + '.o'), ['-O2'] + WARN + inc))
    objs = compile_all(jobs)
    objs += icon_object(game)
    out = os.path.join(B, 'bin')
    os.makedirs(out, exist_ok=True)
    exe = os.path.join(out, game + '.exe')
    run([tool('clang++'), '-mwindows', '-o', exe] + objs + ['-L' + os.path.join(sdl[-1], 'lib'), '-lSDL3', '-ld3d11',
                                                            '-ldxgi', '-ld3dcompiler_47', '-luuid', '-lgdi32', '-ladvapi32', '-lbcrypt', '-static-libstdc++', '-static-libgcc'])
    shutil.copy2(os.path.join(sdl[-1], 'bin', 'SDL3.dll'), out)
    with open(os.path.join(out, game + '.rom'), 'w', encoding='utf-8') as f:
        f.write(os.path.abspath(path) + '\n')
    print(exe)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game', nargs='*')
    ap.add_argument('--games', action='append', default=[])
    ap.add_argument('--headless', action='store_true')
    arg = ap.parse_args()
    found = games.find(arg.games + [os.path.join(ROOT, 'games'), os.path.join(ROOT, '_references')])
    if not found:
        sys.exit('No known game file was found. Put yours into %s; tools/games.py lists the versions.'
                 % os.path.join(ROOT, 'games'))
    for g in arg.game or sorted(found):
        if g not in found:
            sys.exit('%s: its file was not found' % g)
        build(g, found[g], arg.headless)
    if not arg.headless and os.path.isdir(os.path.join(ROOT, 'src', 'launcher')):      # not in the public repositories
        launcher()


if __name__ == '__main__':
    main()
