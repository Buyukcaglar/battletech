# SPDX-License-Identifier: GPL-3.0-or-later
"""Download the pinned compiler, SDL3 and, for the DOS games, the disassembler Capstone and the sources of two Roland
synthesizers (Munt's mt32emu, Nuked-SC55) into tools/external/ (about 200 MB, once). Checked by SHA-256.

Usage: python tools/fetch.py
"""
import hashlib, os, sys, urllib.error, urllib.request, zipfile

EXT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'external')
GH = 'https://github.com/'
# name, SHA-256, size, address, a file that shows it is there, the folder it is unpacked to
FILES = [
    ('llvm-mingw-20261215-ucrt-x86_64.zip', '3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797', 190743735,
     GH + 'mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-x86_64.zip',
     'llvm-mingw-20261215-ucrt-x86_64/bin/clang.exe', ''),
    ('SDL3-devel-3.4.18-mingw.zip', 'cd98158c8d025a816f430a600b4e9526524e6219ee884ec72bd498b80fd3bf58', 5472877,
     GH + 'libsdl-org/SDL/releases/download/release-3.4.18/SDL3-devel-3.4.18-mingw.zip',
     'SDL3-3.4.18/x86_64-w64-mingw32/bin/SDL3.dll', ''),
]
DOS_FILES = [
    ('munt-libmt32emu_2_8_6.zip', '4199b1f1e09f8d9cf94e2360ff35db2019bd0118793fec3ff303a5d784aba52f', 874185,
     GH + 'munt/munt/archive/refs/tags/libmt32emu_2_8_6.zip', 'munt-libmt32emu_2_8_6/mt32emu/src/Synth.cpp', ''),
    ('Nuked-SC55-0.7.0.zip', '162ba0bea9190660bcf1945999aa8a2050c89f3639f605258a21210d6bfc640a', 601008,
     GH + 'jcmoyer/Nuked-SC55/archive/refs/tags/0.7.0.zip', 'Nuked-SC55-0.7.0/src/backend/emu.cpp', ''),
    ('capstone-6.0.0a11-cp38-abi3-win_amd64.whl', '988dd5da237da354def7fa7c8044471109f7dcd880ce3a210d189cec6a97864c', 2496443,
     'https://files.pythonhosted.org/packages/50/4e/f05b905d88a09bc95e626993763ff8cb44635b1fef64369ca244fa562e9c/'
     'capstone-6.0.0a11-cp38-abi3-win_amd64.whl', 'capstone/capstone/__init__.py', 'capstone'),
]
NOT_NEEDED = ('aarch64-w64-mingw32', 'armv7-w64-mingw32', 'arm64ec-w64-mingw32', 'i686-w64-mingw32', 'python')    # of the compiler


def what(name):
    return {'llvm': 'the compiler', 'SDL3': 'SDL3', 'munt': 'Munt', 'Nuked': 'Nuked-SC55', 'capstone': 'Capstone'}[name.split('-')[0]]


def sha(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def download(url, path, note):
    """note(bytes so far); goes on where an earlier attempt ended"""
    have = os.path.getsize(path + '.part') if os.path.exists(path + '.part') else 0
    req = urllib.request.Request(url, headers={'User-Agent': 'fetch.py', **({'Range': 'bytes=%d-' % have} if have else {})})
    with urllib.request.urlopen(req, timeout=60) as r:
        if have and r.status != 206:
            have = 0
        with open(path + '.part', 'ab' if have else 'wb') as f:
            while data := r.read(1 << 18):
                f.write(data)
                have += len(data)
                note(have)
    os.replace(path + '.part', path)


def fetch(dos, note):
    """note(part of the whole, 0 to 1, text)"""
    files = [x for x in FILES + (DOS_FILES if dos else []) if not os.path.exists(os.path.join(EXT, x[4]))]
    down = os.path.join(EXT, '_downloads')
    os.makedirs(down, exist_ok=True)
    total, before = sum(x[2] for x in files) * 1.5, 0            # unpacking counts as half a download
    for name, want, size, url, _, folder in files:
        path = os.path.join(down, name)
        for attempt in range(6):
            if os.path.exists(path):
                if sha(path) == want:
                    break
                os.remove(path)
            try:
                download(url, path, lambda n: note((before + min(n, size)) / total, 'Downloading %s (%d of %d MB)' % (
                    what(name), n >> 20, size >> 20)))
            except OSError as e:
                print(e, flush=True)
                if isinstance(e, urllib.error.HTTPError) and e.code == 416 and os.path.exists(path + '.part'):
                    os.remove(path + '.part')
        else:
            sys.exit('%s could not be downloaded, or is not the expected file. Is the internet connection working?' % name)
        note((before + size) / total, 'Unpacking %s' % what(name))
        with zipfile.ZipFile(path) as z:
            names = [n for n in z.namelist() if not (name.startswith('llvm') and n.split('/')[1] in NOT_NEEDED)]
            for i, n in enumerate(names):                       # the file that shows it is there comes last
                if n != files_probe(name):
                    z.extract(n, os.path.join(EXT, folder))
                if i % 50 == 0:
                    note((before + size * (1 + 0.5 * i / len(names))) / total, 'Unpacking %s' % what(name))
            z.extract(files_probe(name), os.path.join(EXT, folder))
        before += size * 1.5
    note(1, 'Ready')


def files_probe(name):
    probe, folder = next(x[4:] for x in FILES + DOS_FILES if x[0] == name)
    return probe[len(folder) + 1:] if folder else probe


def main():
    last = ['']

    def note(_, text):
        text = text.split(' (')[0]
        if text != last[0]:
            print(text, flush=True)
            last[0] = text
    fetch(os.path.isdir(os.path.join(os.path.dirname(os.path.dirname(EXT)), 'src', 'dos')), note)


if __name__ == '__main__':
    main()
