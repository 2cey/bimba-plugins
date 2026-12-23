"""Zoomed crop of the mockup with labelled gridlines, for tracing layer outlines."""
import sys
from PIL import Image, ImageDraw

x0, y0, x1, y1, scale = map(int, sys.argv[1:6])
im = Image.open("assets/mockup.png").convert("RGB").crop((x0, y0, x1, y1))
im = im.resize((im.width * scale, im.height * scale), Image.LANCZOS)
d = ImageDraw.Draw(im)
for x in range((x0 // 20 + 1) * 20, x1, 20):
    px = (x - x0) * scale
    d.line([(px, 0), (px, im.height)], fill=(0, 255, 0) if x % 100 == 0 else (0, 120, 0), width=1)
    if x % 40 == 0:
        d.text((px + 2, 2), str(x), fill=(0, 255, 0))
for y in range((y0 // 20 + 1) * 20, y1, 20):
    py = (y - y0) * scale
    d.line([(0, py), (im.width, py)], fill=(0, 255, 0) if y % 100 == 0 else (0, 120, 0), width=1)
    if y % 40 == 0:
        d.text((2, py + 2), str(y), fill=(0, 255, 0))
im.save(sys.argv[6])
