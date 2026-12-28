#!/usr/bin/env python3
"""smooth.py SHOT.png: GDOS68K's screen drawn by XGDOSHI in true colour.
(A screen of 16 bits has them within 8.) The black line has greys and nothing else, the red word reds, the blue R blues."""
import sys
from PIL import Image

im = Image.open(sys.argv[1]).convert("RGB")
ok = True
for what, box, test in (
        ("black", (18, 30, 422, 72), lambda r, g, b: max(r, g, b) - min(r, g, b) < 9),
        ("red", (258, 145, 342, 175), lambda r, g, b: r == 255 and abs(g - b) < 9),
        ("blue", (398, 145, 422, 175), lambda r, g, b: b == 255 and abs(r - g) < 9)):
    px = {c for _, c in im.crop(box).getcolors(65536)}
    bad = [c for c in px if not test(*c)]
    # the R is a bitmap the program puts there itself: not smoothed
    if bad or (what != "blue" and len(px) < 12) or len(px) < 2:
        print(f"{what}: {len(px)} colours, wrong ones {bad[:4]}")
        ok = False
sys.exit(not ok)
