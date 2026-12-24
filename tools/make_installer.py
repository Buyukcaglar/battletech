# SPDX-License-Identifier: GPL-3.0-or-later
"""Make the installer for players, build/NAME-Setup.exe, and the .zip for launchers, build/NAME-vV-Windows-x64.zip, from a
public repository's files (run it there).

Usage: python tools/make_installer.py [--version V]
It holds the files that git knows in this folder and the portable Python of python.org (downloaded, checked by SHA-256),
and nothing of the game: the player's computer builds the game from the player's own file (src/installer, tools/setup.py).
"""
import argparse, io, os, shutil, subprocess, sys, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build, fetch, games                          # noqa: E402

ROOT = games.ROOT
PYTHON = ('python-3.14.2-embed-amd64.zip', 'f05e28d161c6b15af64a7cb7f08b4a22b3a6b03eee71baee24ea557b3bdd5798',
          'https://www.python.org/ftp/python/3.14.2/python-3.14.2-embed-amd64.zip')
NEED_MB = 2500


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--version', default=games.version(next(iter(games.GAMES))))
    version = ap.parse_args().version
    titles = {g[1] for g in games.GAMES.values()}
    if len(titles) != 1:
        sys.exit('this is for the repository of one game: see tools/public_tree.py')
    title = titles.pop()
    name = title.replace(' ', '-')
    dos, cart = (any(g[0] == m for g in games.GAMES.values()) for m in ('dos', 'genesis'))
    kinds = ' or '.join(['the DOS CD, or an image of it (.bin or .iso)'] * dos + ['the Genesis cartridge image (.bin, .md, .gen or .zip)'] * cart) + '.'
    out = os.path.join(ROOT, 'build', 'installer')
    os.makedirs(out, exist_ok=True)
    fetch.fetch(False, lambda part, text: None)
    py = os.path.join(fetch.EXT, '_downloads', PYTHON[0])
    if not os.path.exists(py):
        fetch.download(PYTHON[2], py, lambda n: None)
    if fetch.sha(py) != PYTHON[1]:
        sys.exit('%s is not the expected file' % py)
    files = subprocess.run(['git', '-C', ROOT, 'ls-files', '-z'], capture_output=True, check=True).stdout.decode().split('\0')
    data = io.BytesIO()
    with zipfile.ZipFile(data, 'w', zipfile.ZIP_DEFLATED) as z:
        for f in sorted(x for x in files if x):
            info = zipfile.ZipInfo(f, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            with open(os.path.join(ROOT, f), 'rb') as h:
                z.writestr(info, h.read())
    with open(os.path.join(out, 'app.zip'), 'wb') as f:
        f.write(data.getvalue())
    with open(py, 'rb') as f, open(os.path.join(out, 'python.zip'), 'wb') as g:
        g.write(f.read())
    with open(os.path.join(ROOT, 'src', 'host', 'app.manifest'), 'rb') as f, open(os.path.join(out, 'app.manifest'), 'wb') as g:
        g.write(f.read())
    with open(os.path.join(out, 'installer_config.h'), 'w', encoding='utf-8') as f:
        f.write('#define TITLE L"%s"\n#define NAME L"%s"\n#define KINDS L"%s"\n#define FILTER L"%s"\n#define VERSION L"%s"\n#define NEED_MB %d\n#define PROGRAMS %s\n' % (
            title, name, kinds, '*.bin;*.iso;*.img;*.cue;*.dat;*.md;*.gen;*.zip' if dos else '*.bin;*.md;*.gen;*.zip', version, NEED_MB,
            ', '.join('L"%s"' % g for g in games.GAMES)))
    icon = build.icon_of(next(iter(games.GAMES)))
    if icon:
        shutil.copy2(icon, os.path.join(out, 'setup.ico'))
    v = ','.join((version.split('.') + ['0'] * 4)[:4])
    strings = {'CompanyName': 'Strike Series 64bit (independent project)', 'FileDescription': '%s 64bit Setup (unofficial)' % title,
               'FileVersion': version, 'ProductName': '%s 64bit' % title, 'ProductVersion': version, 'LegalCopyright': 'GNU GPL v3 or later',
               'OriginalFilename': '%s-Setup.exe' % name}
    with open(os.path.join(out, 'installer.rc'), 'w', encoding='utf-8') as f:
        f.write(('1 ICON "setup.ico"\n' if icon else '') + '1 24 "app.manifest"\n1 RCDATA "app.zip"\n2 RCDATA "python.zip"\n1 VERSIONINFO\nFILEVERSION %s\nPRODUCTVERSION %s\nBEGIN\n'
                ' BLOCK "StringFileInfo"\n BEGIN\n  BLOCK "040904B0"\n  BEGIN\n%s  END\n END\n BLOCK "VarFileInfo"\n BEGIN\n'
                '  VALUE "Translation", 0x409, 1200\n END\nEND\n' % (v, v, ''.join('   VALUE "%s", "%s"\n' % x for x in strings.items())))
    build.run([build.tool('x86_64-w64-mingw32-windres'), 'installer.rc', '-o', 'installer_rc.o'], cwd=out)
    exe = os.path.join(ROOT, 'build', name + '-Setup.exe')
    build.run([build.tool('clang'), '-O2', '-Wall', '-Wextra', '-municode', '-mwindows', '-static', '-I' + out, '-o', exe,
               os.path.join(ROOT, 'src', 'installer', 'installer.c'), os.path.join(ROOT, 'src', 'host', 'dialog.c'),
               os.path.join(out, 'installer_rc.o'),
               '-lgdi32', '-lole32', '-luuid', '-lshell32', '-lshlwapi', '-ladvapi32'])
    one = os.path.join(out, name + '.exe')
    build.run([build.tool('clang'), '-DPORTABLE', '-O2', '-Wall', '-Wextra', '-Wno-unused-function', '-municode', '-mwindows', '-static', '-I' + out,
               '-o', one, os.path.join(ROOT, 'src', 'installer', 'installer.c'), os.path.join(ROOT, 'src', 'host', 'dialog.c'),
               os.path.join(out, 'installer_rc.o'), '-lgdi32', '-lole32', '-luuid', '-lshell32', '-lshlwapi', '-ladvapi32'])
    pack = os.path.join(ROOT, 'build', '%s-v%s-Windows-x64.zip' % (name, version))
    with zipfile.ZipFile(pack, 'w', zipfile.ZIP_DEFLATED) as z:
        for f, n in ((one, name + '.exe'), (os.path.join(ROOT, 'recomplauncher.json'), 'recomplauncher.json'),
                     (os.path.join(ROOT, 'LICENSE'), 'LICENSE.txt'), (os.path.join(ROOT, 'README.md'), 'README.md')):
            z.write(f, n)
    for f in (exe, pack):
        print('%s %d KB, SHA-256 %s' % (f, os.path.getsize(f) >> 10, fetch.sha(f)))


if __name__ == '__main__':
    main()
