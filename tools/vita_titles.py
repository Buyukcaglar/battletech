# SPDX-License-Identifier: GPL-3.0-or-later
"""python tools/vita_titles.py [GAME ..] [--games DIR]: each game's own title screen as the PS Vita's icon and LiveArea background.

Runs the headless programs (tools/build.py GAME --headless) up to the title and writes assets/titles/GAME/{icon0,bg,startup}.png,
which build_vita.py takes instead of assets/vita/GAME. They are the games' pictures, not ours: tools/public_tree.py leaves them out.
Needs Pillow."""
import os, subprocess, sys, tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build, games                                 # noqa: E402,E401
from PIL import Image, ImageDraw, ImageFilter, ImageFont         # noqa: E402

# frame of the title; the logo's middle and the width that must be seen in the round icon; the background's first column, first line and width
TITLE = {'desert': (2100, 158, 100, 330, 0, 0, 320), 'jungle': (2100, 160, 62, 235, 0, 0, 320),
         'desert-gen': (1020, 160, 72, 300, 0, 6, 320), 'jungle-gen': (1860, 156, 66, 250, 0, 2, 320),
         'urban': (1600, 160, 58, 250, 0, 0, 320), 'battletech': (3700, 163, 100, 290, 30, 31, 264)}


def shot(game, path):
    frame = TITLE[game][0]
    with tempfile.TemporaryDirectory() as t:
        subprocess.run([os.path.join(build.ROOT, 'build', 'bin', game + '_headless.exe'), path, '--frames', str(frame), '--every', str(frame), '--shots', t] +
                       (['--save', t] if games.GAMES[game][0] == 'dos' else []), check=True, stdout=subprocess.DEVNULL)
        return Image.open(sorted(os.path.join(t, f) for f in os.listdir(t) if f.endswith('.ppm'))[-1]).convert('RGB')


def around(pic, cx, cy, size, first, last):
    """a square piece as wide as size; above first and below last it fades into a blur of itself"""
    side = 512
    k = side / size
    soft = pic.crop((0, first, pic.width, last)).resize((side * pic.width // (last - first), side), Image.LANCZOS)
    x = (soft.width - side) // 2
    out = soft.crop((x, 0, x + side, side)).filter(ImageFilter.GaussianBlur(26)).point(lambda v: v * 3 // 4)
    part = pic.crop((cx - size // 2, first, cx - size // 2 + size, last))
    part = part.resize((side, round((last - first) * k)), Image.LANCZOS)
    top = side // 2 - round((cy - first) * k)
    mask = Image.new('L', (1, part.height), 255)
    for y in range(part.height):
        d = min(y if top > 0 else part.height, part.height - 1 - y if top + part.height < side else part.height)
        mask.putpixel((0, y), min(255, d * 255 // 20))
    out.paste(part, (0, top), mask.resize(part.size))
    return out


def pictures(game, pic):
    _, cx, cy, size, x, y, w = TITLE[game]
    to = os.path.join(build.ROOT, 'assets', 'titles', game)
    os.makedirs(to, exist_ok=True)

    def save(name, p):
        p.convert('RGB').quantize(256, dither=Image.Dither.FLOYDSTEINBERG).save(os.path.join(to, name), optimize=True)
    icon = around(pic, cx, cy, size, *(31, 190) if game == 'battletech' else (0, pic.height)).resize((128, 128), Image.LANCZOS)
    if game.endswith('-gen'):                       # its DOS version may be there, too
        d, f = ImageDraw.Draw(icon), ImageFont.truetype(os.path.join(build.TP, 'fonts', 'SourceSans3-Semibold.ttf'), 14)
        d.rounded_rectangle((32, 99, 96, 117), 5, fill=(12, 17, 24), outline=(255, 184, 77))
        d.text((64, 108), 'GENESIS', font=f, fill=(238, 242, 246), anchor='mm')
    save('icon0.png', icon)
    sharp = pic.resize((pic.width * 4, pic.height * 4), Image.NEAREST)           # the pixels stay pixels
    save('bg.png', sharp.crop((x * 4, y * 4, (x + w) * 4, (y + round(w * 500 / 840)) * 4)).resize((840, 500), Image.LANCZOS))
    save('startup.png', sharp.crop((x * 4, y * 4, (x + w) * 4, (y + round(w * 158 / 280)) * 4)).resize((280, 158), Image.LANCZOS))


if __name__ == '__main__':
    a = sys.argv[1:]
    where = [os.path.join(build.ROOT, '_references')]
    if '--games' in a:
        i = a.index('--games')
        where = [a[i + 1]]
        del a[i:i + 2]
    found = games.find(where)
    for g in a or TITLE:
        pictures(g, shot(g, found[g]))
        print(g)
