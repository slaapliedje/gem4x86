#!/usr/bin/env python3
"""spec.py SCREENSHOT: is this m68k/test/spec68k.c's picture, at 32 bpp?"""
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
ox, oy, bad = (im.width - 640) // 2, (im.height - 400) // 2, 0
for y in range(1, 200):
    for x in range(320):
        c = x // 4 % 16
        x1 = 10 * c + (-5 if c & 1 else 1)              # the Spectrum format's rule
        s = 0 if x < x1 else 1 if x < x1 + 160 else 2
        v = (y + s * 7 + c * 31) & 0x777
        want = [(g * 2 * 15 // 14) * 17 for g in (v >> 8, v >> 4 & 7, v & 7)]
        if any(abs(p - q) > 8 for p, q in zip(im.getpixel((ox + 2 * x, oy + 2 * y)), want)):      # 8: the screen may have 16 bits
            bad += 1
print(bad, "of", 199 * 320, "pixels wrong")
sys.exit(bad != 0)
