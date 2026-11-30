"""Plain LiveArea pictures for the players' builder (2026-11-25): no game art in the release.

    python builder/make_livearea_placeholder.py   (needs Pillow; set SHO_PYLIB to an extra module folder if needed)

Writes builder/livearea_placeholder/{pic0.png, bg0.png, startup.png}: a dark grey gradient and plain text in
Pillow's bundled font. pack_builder.py puts them over livearea_art's official pictures in the pack; the icon
(icon0.png, ours) stays.
"""
from pathlib import Path
import sys
import os
if os.environ.get('SHO_PYLIB'): sys.path.insert(0, os.environ['SHO_PYLIB'])
from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parent / 'livearea_placeholder'


def picture(w, h, lines):
    img = Image.new('RGB', (w, h))
    px = img.load()
    for y in range(h):
        for x in range(w):
            t = (x / w * 0.4 + y / h * 0.6)
            v = int(34 - 26 * t)
            px[x, y] = (v + 4, v, v)
    d = ImageDraw.Draw(img)
    y = h // 2 - sum(s for _, s in lines) // 2
    for text, size in lines:
        font = ImageFont.load_default(size)
        tw = d.textlength(text, font=font)
        d.text(((w - tw) / 2, y), text, font=font, fill=(200, 196, 190))
        y += int(size * 1.4)
    img = img.quantize(256, dither=Image.Dither.NONE)   # the Vita installs 8-bit palette pictures only (2026-11-25: RGB gave 0x8010113D)
    pal = img.getpalette(); img.putpalette(pal + [0] * (768 - len(pal)))   # all 256 entries, as the official pictures
    return img


def main():
    OUT.mkdir(exist_ok=True)
    picture(960, 544, [('Silent Hill Origins', 44), ('PS Vita fan port', 22)]).save(OUT / 'pic0.png', bits=8)
    picture(840, 500, [('Silent Hill Origins', 40), ('PS Vita fan port', 20)]).save(OUT / 'bg0.png', bits=8)
    picture(280, 158, [('START', 28)]).save(OUT / 'startup.png', bits=8)
    for p in sorted(OUT.iterdir()):
        depth, kind = p.read_bytes()[24:26]
        print(p.name, Image.open(p).size, p.stat().st_size, 'bits', depth, 'type', kind)
        if (depth, kind) != (8, 3): raise SystemExit('not an 8-bit palette PNG: %s' % p)


if __name__ == '__main__':
    main()
