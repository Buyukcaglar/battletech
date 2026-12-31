# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the PS Vita versions: a VPK for each game, without anything of the game's own data.

Usage: python3 tools/build_vita.py [GAME]... [--games DIR]... [--sdk DIR]
       python3 tools/build_vita.py [GAME]... --linux-arm      (tests: GAME_arm, the headless program for qemu-arm)

Runs on Linux (on Windows: in WSL) with VitaSDK, its SDL3 package included. The programs are recompiled from the user's
own files as tools/build.py does it; what the player has to copy to the console is in docs/30-vita.md.
"""
import argparse, os, shutil, subprocess, sys, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build, games                                 # noqa: E402,E401
from games import ROOT                              # noqa: E402

TP = os.path.join(ROOT, 'third_party')
SRC = os.path.join(ROOT, 'src')
OUT = os.environ.get('STRIKE_OUT') or os.path.join(ROOT, 'build')      # in WSL its own disk is much faster than Windows'
WARN = ['-Wall', '-Wextra', '-Wno-unused-label', '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-unused-parameter',
        '-Wno-format-truncation', '-Wno-psabi']
# the console's name for each: four letters and five digits; the DOS versions end with 1, the Genesis versions with 2
TITLE_ID = {'desert': 'DSTR00001', 'desert-gen': 'DSTR00002', 'jungle': 'JSTR00001', 'jungle-gen': 'JSTR00002', 'urban': 'USTR00002',
            'battletech': 'BTCH00002'}
# below the bubble: both versions of a game can be there
SHORT = {'desert': 'Desert Strike', 'desert-gen': 'Desert Strike (Genesis)', 'jungle': 'Jungle Strike', 'jungle-gen': 'Jungle Strike (Genesis)',
         'urban': 'Urban Strike', 'battletech': 'BattleTech'}
# where the player puts the game's file, below ux0:data
DATA = {'desert': 'DesertStrike', 'desert-gen': 'DesertStrikeGenesis', 'jungle': 'JungleStrike', 'jungle-gen': 'JungleStrikeGenesis',
        'urban': 'UrbanStrike', 'battletech': 'BattleTech'}
LIBS = ('SDL3 m SceGxm_stub SceDisplay_stub SceCtrl_stub SceAppMgr_stub SceAppUtil_stub SceAudio_stub SceAudioIn_stub SceSysmodule_stub '
        'SceIofilemgr_stub SceCommonDialog_stub SceTouch_stub SceHid_stub SceMotion_stub ScePower_stub SceProcessmgr_stub SceCamera_stub SceRtc_stub').split()
SHADERS = ('vertex', 'plain', 'rows', 'rows_apart', 'rows_bare', 'rows_apart_bare', 'lines', 'tube', 'tube_rim', 'glow', 'glow_down', 'note')      # as cg_program in src/vita/shaders.h


def machine_of(game):
    return games.GAMES[game][0]


def jobs_of(game, path):
    """what tools/build.py compiles for a game's machine, and the include folders"""
    jobs, inc = (build.dos_game if machine_of(game) == 'dos' else build.genesis_game)(game, path)
    o = os.path.join(build.B, 'obj', game)
    os.makedirs(o, exist_ok=True)
    if machine_of(game) == 'dos':
        jobs = [(j[0], j[1], j[2] + ['-DSOUND_THREAD']) if j[0].endswith(os.path.join('dos', 'sound.c')) else j for j in jobs]
    if machine_of(game) == 'genesis':               # the sound chip on a core of its own: src/genesis/sound.c
        jobs = [(os.path.join(SRC, 'genesis', 'opn2_split.c'), j[1].replace('ym3438.o', 'opn2_split.o'), j[2]) if j[0].endswith('ym3438.c') else
                (j[0], j[1], j[2] + ['-DSOUND_THREAD', '-DFM_FAST']) if j[0].endswith(('sound.c', 'headless.c')) else j for j in jobs]
    if machine_of(game) == 'genesis':
        jobs.append((os.path.join(SRC, 'genesis', 'fm_fast.cpp'), os.path.join(build.B, 'obj', 'genesis', 'fm_fast.o'), ['-O3', '-w', '-std=c++17', '-fno-exceptions', '-fno-rtti', '-I' + os.path.join(SRC, 'host'), '-I' + os.path.join(TP, 'ymfm')]))
        jobs += [(os.path.join(TP, 'ymfm', n + '.cpp'), os.path.join(build.B, 'obj', 'genesis', n + '.o'), ['-O3', '-w', '-std=c++17', '-fno-exceptions', '-fno-rtti'])
                 for n in ('ymfm_opn', 'ymfm_ssg', 'ymfm_adpcm')]
    jobs.append((os.path.join(SRC, machine_of(game), 'scene_%s.c' % game), os.path.join(o, 'scene_game.o'), ['-O2'] + inc))
    name = os.path.join(o, 'name.c')
    build.write_if_changed(name, 'const char game_title[] = "%s", game_id[] = "%s", game_dos[] = "%s", game_sha1[] = "%s", game_version[] = "%s", '
                           'game_page[] = "%s", game_terms[] = {%s, 0};\n' % (
                               games.GAMES[game][1], game, games.GAMES[game][3][:-4] if machine_of(game) == 'dos' else '', games.GAMES[game][4],
                               games.version(game), games.page(game), ','.join(str(b) for b in build.licences(game, True).replace('\r', '').encode())))
    jobs.append((name, os.path.join(o, 'name.o'), ['-O1']))
    return jobs, inc


def setup(cc, out, arch):
    """tools/build.py with another compiler"""
    build.B = out
    build.WARN[:] = WARN + build.EXTRA
    build.tool = lambda name: 'gcc' if name == 'host' else cc
    build.ARCH[:] = arch


def linux_arm(game, path):
    setup('arm-linux-gnueabihf-gcc', os.path.join(OUT, 'arm'), ARCH + ['-D_GNU_SOURCE'])
    jobs, inc = jobs_of(game, path)
    m = machine_of(game)
    jobs.append((os.path.join(SRC, m, 'headless.c'), os.path.join(build.B, 'obj', game, 'headless.o'), ['-O2'] + WARN + inc + ['-DSOUND_THREAD']))
    objs = build.compile_all(jobs)
    exe = os.path.join(build.B, game + '_arm')
    build.run(['arm-linux-gnueabihf-gcc', '-static', '-o', exe] + objs + ['-lstdc++', '-lm', '-lpthread'])
    print(exe)


ARCH = ['-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard', '-mthumb', '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off']


def shader_file(dev):
    """the compiled GPU programs as C"""
    c = os.path.join(build.B, 'obj', 'vita', 'gxp.c')
    os.makedirs(os.path.dirname(c), exist_ok=True)
    text = 'typedef struct { const unsigned char *data; unsigned size; } Gxp;\n'
    rows = []
    for n in SHADERS:
        p = os.path.join(SRC, 'vita', 'shaders', n + '.gxp')
        d = b'' if dev else open(p, 'rb').read()
        text += 'static const unsigned char g_%s[] __attribute__((aligned(16))) = {%s};\n' % (n, ','.join(map(str, d or b'\0')))
        rows.append('{g_%s, %d}' % (n, len(d)))
    build.write_if_changed(c, text + 'const Gxp gxp_built_in[] = {%s};\n' % ', '.join(rows))
    return c


def pictures(game):
    """{path in the package: PNG}: the bubble and the LiveArea, made by tools/vita_art.py"""
    d = os.path.join(ROOT, 'assets', 'titles', game)            # the game's title screen, made by tools/vita_titles.py
    if not os.path.isdir(d):
        d = os.path.join(ROOT, 'assets', 'vita', game)
    return {'sce_sys/' + ('' if n == 'icon0.png' else 'livearea/contents/') + n: open(os.path.join(d, n), 'rb').read() for n in ('icon0.png', 'bg.png', 'startup.png')}


def livearea(game):
    def text(frame, how, style, t):
        return ('  <frame id="%s">\n    <liveitem>\n      <text align="left" text-align="left" word-wrap="off" ellipsis="on"%s>\n        <str %s>%s</str>\n'
                '      </text>\n    </liveitem>\n  </frame>\n' % (frame, how, style, t))
    return ('<?xml version="1.0" encoding="utf-8"?>\n<livearea style="psmobile" format-ver="01.00" content-rev="1">\n  <livearea-background>\n'
            '    <image>bg.png</image>\n  </livearea-background>\n  <gate>\n    <startup-image>startup.png</startup-image>\n  </gate>\n' +
            text('frame2', ' valign="bottom" text-valign="bottom"', 'color="#ffffff" size="36" bold="on" shadow="on"', SHORT[game]) +
            text('frame4', '', 'color="#ffffff" size="18" shadow="on"', 'v%s for PS Vita' % games.version(game)) + '</livearea>\n')


def vita(game, path, sdk, dev):
    """build/vita/NAME.vpk; dev: the program that compiles the shaders (--shaders)"""
    def tool(name):
        return os.path.join(sdk, 'bin', name)
    os.environ['VITASDK'] = sdk
    os.environ['PATH'] = os.path.join(sdk, 'bin') + os.pathsep + os.environ['PATH']
    setup(tool('arm-vita-eabi-gcc'), os.path.join(OUT, 'vita'), ARCH + ['-D__vita__', '-D_GNU_SOURCE'])
    jobs, inc = jobs_of(game, path)
    data = 'ux0:data/%s/' % DATA[game]
    name = os.path.join(build.B, 'obj', game, 'vita_name.c')
    build.write_if_changed(name, 'const char vita_title_id[] = "%s", vita_data[] = "%s";\n' % (TITLE_ID[game], data))
    jobs.append((name, name[:-2] + '.o', ['-O1']))
    c = shader_file(dev)
    jobs.append((c, c[:-2] + ('_dev.o' if dev else '.o'), ['-O1']))
    jobs.append(build.font_job('Semibold', 'font_data', 'font'))
    host = ['-I' + os.path.join(SRC, 'host'), '-I' + os.path.join(SRC, 'vita'), '-I' + os.path.join(TP, 'stb')]
    flags = ['-O2'] + WARN + host + (['-DSHADER_DEV'] if dev else [])
    for f in ('host/note', 'host/input', 'host/options', 'host/main', 'vita/video', 'vita/plat') + (('vita/shader_dev',) if dev else ()):
        jobs.append((os.path.join(SRC, f + '.c'), os.path.join(build.B, 'obj', 'host_dev' if dev else 'host', f.replace('/', '_') + '.o'), flags))
    f = machine_of(game) + '_host'
    jobs.append((os.path.join(SRC, 'host', f + '.c'), os.path.join(build.B, 'obj', 'host', f + '.o'), ['-O2'] + WARN + inc + host))
    objs = build.compile_all(jobs)
    o = os.path.join(build.B, 'obj', game)
    elf, velf, eboot, sfo = (os.path.join(o, n) for n in ('game.elf', 'game.velf', 'eboot.bin', 'param.sfo'))
    link = ([tool('arm-vita-eabi-g++')] + ARCH + ['-Wl,-q', '-Wl,--gc-sections', '-Wl,-z,nocopyreloc', '-o', elf] + objs +
            ['-l' + l for l in LIBS + (['SceShaccCg_stub', 'SceKernelModulemgr_stub'] if dev else [])] + ['-lstdc++', '-lpthread', '-lm'])
    build.run(link)
    if subprocess.run([tool('vita-elf-create'), elf, velf], capture_output=True).returncode:
        # The tool puts some KB behind the code, and there is no room when that ends just before a boundary of 64 KB.
        pad = os.path.join(o, 'pad.c')
        build.write_if_changed(pad, '__attribute__((used)) const char code_pad[8192] = {1};\n')
        build.run([tool('arm-vita-eabi-gcc')] + ARCH + ['-c', pad, '-o', pad[:-2] + '.o'])
        build.run(link + ['-Wl,--undefined=code_pad', pad[:-2] + '.o'])
        build.run([tool('vita-elf-create'), elf, velf])
    build.run([tool('vita-make-fself'), '-s', '-c', velf, eboot])
    build.run([tool('vita-mksfoex'), '-s', 'TITLE_ID=' + TITLE_ID[game], '-s', 'APP_VER=%05.2f' % float(games.version(game)), '-d', 'ATTRIBUTE2=12',
               '-s', 'STITLE=' + SHORT[game], SHORT[game], sfo])
    os.makedirs(os.path.join(ROOT, 'build', 'vita', game), exist_ok=True)
    shutil.copy(eboot, os.path.join(ROOT, 'build', 'vita', game, 'eboot.bin'))
    vpk = os.path.join(ROOT, 'build', 'vita', DATA[game] + ('-shaders' if dev else '') + '.vpk')
    with zipfile.ZipFile(vpk, 'w', zipfile.ZIP_DEFLATED) as z:
        z.write(eboot, 'eboot.bin')
        z.write(sfo, 'sce_sys/param.sfo')
        for n, d in pictures(game).items():
            z.writestr(n, d)
        z.writestr('sce_sys/livearea/contents/template.xml', livearea(game))
        z.writestr('LICENSES.txt', build.licences(game, True))
    print('%s (%.1f MB)' % (vpk, os.path.getsize(vpk) / 1e6))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game', nargs='*')
    ap.add_argument('--games', action='append', default=[])
    ap.add_argument('--sdk', default=os.environ.get('VITASDK') or os.path.expanduser('~/vitasdk'))
    ap.add_argument('--linux-arm', action='store_true')
    ap.add_argument('--shaders', action='store_true', help='a program that compiles src/vita/shaders.h (needs libshacccg.suprx)')
    arg = ap.parse_args()
    found = games.find(arg.games or [os.path.join(ROOT, 'games'), os.path.join(ROOT, '_references')])
    if not found:
        sys.exit('No known game file was found. Put yours into %s; tools/games.py lists the versions.' % os.path.join(ROOT, 'games'))
    for g in arg.game or sorted(found):
        if g not in found:
            sys.exit('%s: its file was not found' % g)
        if arg.linux_arm:
            linux_arm(g, found[g])
        else:
            vita(g, found[g], arg.sdk, arg.shaders)


if __name__ == '__main__':
    main()
