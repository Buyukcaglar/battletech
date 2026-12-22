# SPDX-License-Identifier: GPL-3.0-or-later
"""Put a directory's .ppm pictures on one sheet.  Usage: python tools/sheet.py OUT.png DIR [COLUMNS]"""
import glob, os, sys
from PIL import Image, ImageDraw
files = sorted(glob.glob(os.path.join(sys.argv[2], '*.ppm')))
cols = int(sys.argv[3]) if len(sys.argv) > 3 else 5
if files:
    ims = [Image.open(f) for f in files]
    w, h = max(i.width for i in ims), max(i.height for i in ims)
    s = Image.new('RGB', (cols * w, -(-len(ims) // cols) * h))
    for n, i in enumerate(ims):
        ImageDraw.Draw(i).text((2, 2), os.path.basename(files[n])[:-4].lstrip('0'), fill=(255, 255, 0))
        s.paste(i, (n % cols * w, n // cols * h))
    s.save(sys.argv[1])
