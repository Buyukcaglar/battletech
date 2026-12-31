# SPDX-License-Identifier: GPL-3.0-or-later
"""The games the project knows: which file each is made from, found by its SHA-1 wherever it lies."""
import hashlib, os, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'x86'))
import iso                                          # noqa: E402

# id: (machine, title, version, size of the cartridge, or name of the data file on the CD, SHA-1 of that)
GAMES = {
    'battletech': ('genesis', 'BattleTech', 'Genesis, USA', 0x200000, 'ee22ae12053928b652f9b9f513499181b01c8429'),
}
VERSIONS = {'battletech': '1.3', 'desert': '1.1', 'desert-gen': '1.1', 'jungle': '1.1', 'jungle-gen': '1.1', 'urban': '1.1'}                    # of the published games, for the About box, the installers and the releases; else 1.0
IMAGES = ('.bin', '.iso', '.img')


def version(game):
    return VERSIONS.get(game, '1.0')


def page(game):
    """The web address of the repository that the game is published in."""
    name = game.split('-')[0]
    return 'https://github.com/Buyukcaglar/' + (name if name == 'battletech' else name + '-strike')


def data_file(path, name):
    """A file of a DOS game: path is a CD image or the folder with the CD's files. None: not there."""
    if os.path.isdir(path):
        for f in os.listdir(path):
            if f.upper() == name:
                with open(os.path.join(path, f), 'rb') as h:
                    return h.read()
        return None
    image = iso.Image(path)
    return image.file(name) if name in image.files else None


def find(folders):
    """{id: path} of the known files below the folders (a file is looked at itself); for a DOS game a CD image, or a folder with the CD's files."""
    want = {GAMES[g][4]: g for g in GAMES}
    sizes = {GAMES[g][3] for g in GAMES if GAMES[g][0] == 'genesis'}
    data = [GAMES[g][3] for g in GAMES if GAMES[g][0] == 'dos']
    out = {}
    for folder in folders:
        for d, _, files in [(os.path.dirname(folder), [], [os.path.basename(folder)])] if os.path.isfile(folder) else os.walk(folder):
            for f in sorted(files):
                p = os.path.join(d, f)
                if not os.path.isfile(p):
                    continue
                if f.upper() in data:
                    with open(p, 'rb') as h:
                        g = want.get(hashlib.sha1(h.read()).hexdigest())
                    if g:
                        out.setdefault(g, d)
                elif os.path.getsize(p) in sizes:
                    with open(p, 'rb') as h:
                        g = want.get(hashlib.file_digest(h, 'sha1').hexdigest())
                    if g:
                        out.setdefault(g, p)
                elif f.lower().endswith(IMAGES) and os.path.getsize(p) > 20 << 20:
                    try:
                        image = iso.Image(p)
                    except (OSError, IndexError, struct.error):
                        continue
                    for n in data:
                        g = want.get(hashlib.sha1(image.file(n)).hexdigest()) if n in image.files else None
                        if g:
                            out.setdefault(g, p)
    return out
