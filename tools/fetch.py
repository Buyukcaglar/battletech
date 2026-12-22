# SPDX-License-Identifier: GPL-3.0-or-later
"""Download the pinned compiler, SDL3 and, for the DOS games, the sources of two Roland synthesizers (Munt's mt32emu,
Nuked-SC55) into tools/external/ (about 200 MB, once). Checked by SHA-256.

Usage: python tools/fetch.py
"""
import hashlib, os, sys, urllib.request, zipfile

EXT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'external')
GH = 'https://github.com/'
FILES = [
    ('llvm-mingw-20261215-ucrt-x86_64.zip', '3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797',
     GH + 'mstorsjo/llvm-mingw/releases/download/20261215/', 'llvm-mingw-20261215-ucrt-x86_64/bin/clang.exe'),
    ('SDL3-devel-3.4.18-mingw.zip', 'cd98158c8d025a816f430a600b4e9526524e6219ee884ec72bd498b80fd3bf58',
     GH + 'libsdl-org/SDL/releases/download/release-3.4.18/', 'SDL3-3.4.18/x86_64-w64-mingw32/bin/SDL3.dll'),
    ('munt-libmt32emu_2_8_6.zip', '4199b1f1e09f8d9cf94e2360ff35db2019bd0118793fec3ff303a5d784aba52f',
     GH + 'munt/munt/archive/refs/tags/libmt32emu_2_8_6.zip', 'munt-libmt32emu_2_8_6/mt32emu/src/Synth.cpp'),
    ('Nuked-SC55-0.7.0.zip', '162ba0bea9190660bcf1945999aa8a2050c89f3639f605258a21210d6bfc640a',
     GH + 'jcmoyer/Nuked-SC55/archive/refs/tags/0.7.0.zip', 'Nuked-SC55-0.7.0/src/backend/emu.cpp'),
]


def sha(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def main():
    down = os.path.join(EXT, '_downloads')
    os.makedirs(down, exist_ok=True)
    dos = os.path.isdir(os.path.join(os.path.dirname(os.path.dirname(EXT)), 'src', 'dos'))
    for name, want, url, probe in FILES if dos else FILES[:2]:
        if os.path.exists(os.path.join(EXT, probe)):
            continue
        path = os.path.join(down, name)
        for attempt in range(5):
            if os.path.exists(path) and sha(path) == want:
                break
            print('downloading %s ...' % name, flush=True)
            try:
                urllib.request.urlretrieve(url if url.endswith('.zip') else url + name, path)   # a folder, or the file itself
            except OSError as e:
                print('  %s, trying again' % e)
        else:
            sys.exit('%s could not be downloaded, or is not the expected file' % name)
        print('unpacking %s ...' % name, flush=True)
        with zipfile.ZipFile(path) as z:
            z.extractall(EXT)


if __name__ == '__main__':
    main()
