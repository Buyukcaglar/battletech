# SPDX-License-Identifier: GPL-3.0-or-later
"""python tools/vita_art.py: the PS Vita versions' pictures, assets/vita/GAME/*.png, from assets/GAME.ico. Needs Pillow.
The console wants PNG files with at most 256 colours, of these very sizes."""
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build, games                                 # noqa: E402,E401
from PIL import Image, ImageDraw, ImageFont         # noqa: E402


def pictures(game):
    icon = Image.open(build.icon_of(game))
    icon = icon.ico.getimage(max(icon.ico.sizes())).convert('RGBA')
    font = os.path.join(build.TP, 'fonts', 'SourceSans3-Semibold.ttf')
    to = os.path.join(build.ROOT, 'assets', 'vita', game)
    os.makedirs(to, exist_ok=True)

    def save(name, pic):
        pic.convert('RGB').quantize(256, dither=Image.Dither.FLOYDSTEINBERG).save(os.path.join(to, name), optimize=True)

    def ground(w, h):
        """the panel's dark blue, darker below"""
        g = Image.new('RGBA', (1, h))
        for y in range(h):
            t = y / (h - 1)
            g.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip((34, 45, 58), (12, 17, 24))) + (255,))
        return g.resize((w, h))
    pic = ground(128, 128)
    small = icon.resize((120, 120), Image.LANCZOS)
    pic.alpha_composite(small, (4, 4))
    if game.endswith('-gen'):                       # its DOS version may be there, too
        d, f = ImageDraw.Draw(pic), ImageFont.truetype(font, 17)
        d.rounded_rectangle((24, 100, 104, 122), 6, fill=(12, 17, 24, 255), outline=(255, 184, 77, 255))
        d.text((64, 111), 'GENESIS', font=f, fill=(238, 242, 246, 255), anchor='mm')
    save('icon0.png', pic)
    pic = ground(840, 500)
    pic.alpha_composite(icon.resize((300, 300), Image.LANCZOS), (60, 70))
    save('bg.png', pic)
    pic = ground(280, 158)
    pic.alpha_composite(icon.resize((112, 112), Image.LANCZOS), (84, 23))
    save('startup.png', pic)


if __name__ == '__main__':
    for g in games.GAMES:
        pictures(g)
