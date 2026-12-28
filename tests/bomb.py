#!/usr/bin/env python3
"""bomb.py ALERT.png AFTER.png ENDED.png: an alert is up, then not, and the pointer at 300,340 is an arrow both times."""
import sys
from PIL import Image
w, x, e = (Image.open(f).convert("RGB") for f in sys.argv[1:4])
bad = []
many = lambda im: len(im.crop((200, 160, 440, 310)).getcolors(65536)) > 1
if not many(w): bad.append("no alert")
for n, im in (("after the crash", x), ("after its end", e)):
    if many(im): bad.append(n + ": something is left")
    ink = lambda box: sum(c for c, p in im.crop(box).getcolors(65536) if p != im.getpixel((250, 330)))
    # an arrow starts at its hot spot; an hourglass is around it
    if ink((285, 325, 299, 338)) or not ink((300, 340, 312, 356)): bad.append(n + ": no arrow")
print("\n".join(bad), end="\n" if bad else ""); sys.exit(bool(bad))
