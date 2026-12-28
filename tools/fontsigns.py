#!/usr/bin/env python3
"""fontsigns.py FILE.c... -- draws the euro sign (238, where Calamus and others have it; it was the "element of" sign) and the
currency sign (222, it was the "logical and") into EmuTOS's system fonts, wherever one of their tables is in a file."""
import re
import sys

EURO, CURRENCY = 0xEE, 0xDE
SIGNS = {
    16: {EURO: ["", "", "...####.", "..##..##", "..##....", "..##....", "######..", "..##....", "######..", "..##....", "..##....", "..##..##", "...####."],
         CURRENCY: ["", "", "", "", "##...##.", ".#####..", ".##.##..", "##...##.", ".##.##..", ".#####..", "##...##."]},
    8: {EURO: ["..####..", ".##..##.", "####....", ".##.....", "####....", ".##..##.", "..####.."],
        CURRENCY: ["", "##...##.", ".#####..", ".##.##..", ".#####..", "##...##."]},
    6: {EURO: ["..##..", ".#....", "####..", ".#....", "..##.."], CURRENCY: ["#...#.", ".###..", ".#.#..", ".###..", "#...#."]}}
SIZE = {576: (6, 6), 1024: (8, 8), 2048: (8, 16)}       # words in the table: a cell's width and height

for path in sys.argv[1:]:
    s, n = open(path, encoding="utf-8").read(), 0
    def table(m):
        global n
        v = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]{4}", m.group(0))]
        if len(v) not in SIZE:
            return m.group(0)
        w, h = SIZE[len(v)]
        line = len(v) // h
        for c, rows in SIGNS[h].items():
            for y in range(h):
                r = (rows[y] if y < len(rows) else "").ljust(w, ".")
                for i, dot in enumerate(r):
                    x = c * w + i
                    bit = 0x8000 >> (x & 15)
                    v[y * line + x // 16] = v[y * line + x // 16] | bit if dot == "#" else v[y * line + x // 16] & ~bit
        n += 1
        it = iter(v)
        return re.sub(r"0x[0-9a-fA-F]{4}", lambda _: "0x%04x" % next(it), m.group(0))
    s = re.sub(r"\{\s*(?:0x[0-9a-fA-F]{4},?\s*){500,}\}", table, s)
    open(path, "w", encoding="utf-8").write(s)
    print(path, n, "fonts")
