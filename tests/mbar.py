#!/usr/bin/env python3
"""mbar.py SHOT.png...: the desktop is there: its menu, and nothing below, beside the icons, but the background."""
import sys
from PIL import Image
bad = []
for f in sys.argv[1:]:
    im = Image.open(f).convert("RGB")
    if len(im.crop((90, 24, 440, 380)).getcolors(65536)) != 1: bad.append(f + ": something on the desktop")
    if (0, 0, 0) not in {c for _, c in im.crop((160, 2, 230, 16)).getcolors(65536)}: bad.append(f + ": no menu")
print("\n".join(bad), end="\n" if bad else ""); sys.exit(bool(bad))
