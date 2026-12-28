#!/usr/bin/env python3
"""gen_winfont.py [PREVIEW.png] > win/fonts.c: the Windows runner's fonts, as bitmaps, from DejaVu Sans Condensed (whose
licence asks that changed versions go by another name; licenses/dejavu.txt). Code page 1252; sizes in pixels."""
import sys
from PIL import Image, ImageDraw, ImageFont
D = "/usr/share/fonts/TTF/DejaVuSansCondensed%s.ttf"
FONTS = [(11, 0), (11, 1), (13, 0), (13, 1), (16, 0), (16, 1), (24, 0), (24, 1)]
print("/* Made by tools/gen_winfont.py from DejaVu Sans Condensed: (c) 2003 Bitstream, Inc., changes in the public domain;\n * licenses/dejavu.txt. Each character: its width, then its rows from the top, bit 31 on the left. */\n#include \"gdi.h\"\n")
prev = Image.new("1", (900, 420), 1)
y0 = 4
info = []
for k, (px, bold) in enumerate(FONTS):
    f = ImageFont.truetype(D % ("-Bold" if bold else ""), px)
    asc, desc = f.getmetrics()
    h = asc + desc
    rows, wid = [], []
    for c in range(32, 256):
        ch = bytes([c]).decode("cp1252", "replace")
        if ch == "�": ch = "?"
        w = max(1, round(f.getlength(ch)))
        im = Image.new("1", (w + 8, h), 0)
        ImageDraw.Draw(im).text((0, 0), ch, font=f, fill=1)
        wid.append(w)
        for y in range(h):
            v = 0
            for x in range(min(w + 1, 32)):
                if im.getpixel((x, y)): v |= 1 << (31 - x)
            rows.append(v)
    print("static const u8 w%d[224] = {%s};" % (k, ",".join(map(str, wid))))
    print("static const u32 b%d[224 * %d] = {\n%s\n};" % (k, h, "\n".join("\t" + ",".join("0x%X" % v if v > 9 else str(v) for v in rows[i:i + 16]) + "," for i in range(0, len(rows), 16))))
    avg = sum(wid[ord(c) - 32] for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") / 52
    info.append("\t{ %d, %d, %d, %d, %d, w%d, b%d }," % (px, bold, h, asc, round(avg), k, k))
    ImageDraw.Draw(prev).text((4, y0), "The quick brown fox jumps over the lazy dog. Unreal Tournament Setup < Back Next > 0123", font=f, fill=0)
    y0 += h + 6
print("const struct font fonts[] = {\n%s\n};\nconst int nfonts = %d;" % ("\n".join(info), len(FONTS)))
if len(sys.argv) > 1: prev.resize((1350, 630), 0).save(sys.argv[1]); print("".join(info), file=sys.stderr)
