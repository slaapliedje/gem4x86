#!/bin/bash
# tests/dos.sh: DOS programs on the i386 kernel (dos/). make test-dos runs it.
#   DOSTEST.EXE  dos/test/dostest.c, built with Open Watcom ($WATCOM); what it reports
#                must be dostest.txt, which is DOSBox's
#   GFXTEST.EXE  dos/test/gfxtest.c: modes 13h, 12h and planes, the mouse pointer, and TOS's screen after it
#   SBTEST.EXE   dos/test/sbtest.c: AdLib, Sound Blaster and speaker, recorded and measured; sbtest.txt is DOSBox's
#   XMSTEST.EXE, EXTTEST.EXE  extra memory, and a 32-bit program with DOS/4GW (dos/dpmi.c); as in DOSBox
#   GACS.EXE     the DOS build in $GACS (skipped without it): started from the
#                desktop, used with keys; its text screen is read off the pixels
set -u
cd "$(dirname "$0")/.."
export MTOOLS_SKIP_CHECK=1 WATCOM=${WATCOM:-/opt/watcom}
GACS=${GACS:-none}
fails=0
say() { if [ "$1" = 0 ]; then echo "PASS dos-$2"; else echo "FAIL dos-$2"; fails=$((fails + 1)); fi; }
if [ -x "$WATCOM/binl64/wcl" ]; then
	rm -rf build/test-dos/t; mkdir -p build/test-dos/t
	PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl -q -bt=dos -ml -0 -w0 dos/test/dostest.c -fo=build/test-dos/dostest.o \
		-fe=build/test-dos/t/DOSTEST.EXE || exit 1
	timeout 100 tests/dos.py calls build/test-dos/t "type:dostest /f" wait:9 "type:echo over" until:over > /dev/null
	mtype -i build/test-dos/calls.img@@1048576 ::OUT.TXT | tr -d '\r' > build/test-dos/calls.txt
	diff dos/test/dostest.txt build/test-dos/calls.txt; say $? "calls (as DOSBox)"
	mkdir -p build/test-dos/x
	PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl -q -bt=dos -ml -0 -w0 dos/test/gfxtest.c -fo=build/test-dos/gfxtest.o \
		-fe=build/test-dos/x/GFXTEST.EXE || exit 1
	BOOT=gem timeout 100 tests/dos.py gfx build/test-dos/x at:46,95 double: wait:3 shot:0 at:206,95 double: wait:5 shot:1 key:a \
		wait:3 shot:2 key:b wait:1 shot:3 key:c wait:2 shot:4 key:d wait:4 key:spc wait:2 at:300,430 wait:1 shot:5 > /dev/null
	python3 - <<'PY'
import sys
from PIL import Image
i = [Image.open(f"build/test-dos/gfx-{n}.png").convert("RGB") for n in range(6)]
near = lambda p, q: all(abs(a - b) <= 6 for a, b in zip(p, q))
bad = []
def want(what, ok):
    if not ok: bad.append(what)
want("sizes", [x.size for x in i] == [(640, 480), (640, 400), (640, 480), (640, 480), (640, 400), (640, 480)])
c = lambda v: (v // 4 * 255 // 63, (63 - v // 4) * 255 // 63, (v % 64) * 255 // 63)
want("mode 13h", not bad and all(near(i[1].getpixel((2 * x, 2 * y)), c((x ^ y) & 255)) for x in range(0, 320, 7) for y in range(0, 200, 5)))
ega = [0, 0xAA, 0xAA00, 0xAAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA, 0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF]
rgb = lambda v: (v >> 16, v >> 8 & 255, v & 255)
want("mode 12h", all(near(i[3].getpixel((40 * k + 30, y)), rgb(ega[k])) for k in range(16) for y in (0, 210, 479)))
want("exclusive or", all(near(i[3].getpixel((19, y)), (255, 255, 255)) and near(i[3].getpixel((18, y)), (0, 0, 0)) for y in range(0, 480, 9)))
changed = [(x, y) for x in range(640) for y in range(480) if i[2].getpixel((x, y)) != i[3].getpixel((x, y))]
want("pointer", len(changed) > 60 and all(100 <= x < 116 and 200 <= y < 216 for x, y in changed))
want("planes", all(near(i[4].getpixel((2 * x, 100)), (x % 4 * 64, 0, 255)) for x in range(320)))
want("the desktop again", sum(i[0].getpixel((x, y)) != i[5].getpixel((x, y)) for x in range(0, 640, 2) for y in range(20, 420, 2)) < 700)
print("   ", len(changed), "pixels of pointer", bad); sys.exit(bool(bad))
PY
	say $? "graphics on the VGA card"
	mkdir -p build/test-dos/s
	PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl -q -bt=dos -ml -0 -w0 dos/test/sbtest.c -fo=build/test-dos/sbtest.o \
		-fe=build/test-dos/s/SBTEST.EXE || exit 1
	WAV=build/test-dos/sb.wav timeout 100 tests/dos.py sb build/test-dos/s type:sbtest wait:15 > /dev/null
	mtype -i build/test-dos/sb.img@@1048576 ::OUT.TXT | tr -d '\r' > build/test-dos/sb.txt
	diff dos/test/sbtest.txt build/test-dos/sb.txt; say $? "Sound Blaster (as DOSBox)"
	python3 - <<'PY'
import struct, sys
import numpy as np
b = open("build/test-dos/sb.wav", "rb").read(); rate = struct.unpack("<I", b[24:28])[0]
a = np.frombuffer(b[44:44 + (len(b) - 44) // 4 * 4], "<i2").reshape(-1, 2)[:, 0].astype(int)
w = rate // 100; m = a[:len(a) // w * w].reshape(-1, w); loud = (m.max(1) - m.min(1)) > 700
segs, s, gap = [], None, 0
for i, l in enumerate(list(loud) + [False] * 9):
    if l:
        s = i if s is None else s; e = i; gap = 0
    elif s is not None:
        gap += 1
        if gap > 7:
            if e - s > 12: segs.append((s * w, (e + 1) * w))
            s = None
# pitch, and how strong its 2nd, 3rd, 5th and 7th overtones are (as DOSBox has them)
WANT = [("AdLib", 440, (0, 0, 0, 0)), ("AdLib, modulated", 2200, (0, .076, .190, 0)), ("AdLib, dying away", 1046, (0, 0, 0, 0)),
        ("one DMA block", 1008, (0, 0, 0, 0)), ("DMA blocks in a row", 500, (0, 0, 0, 0)), ("speaker", 800, (0, .33, .2, .13))]
bad = [] if len(segs) >= 6 else ["%d sounds, not 6" % len(segs)]
for (name, hz, over), (s, e) in zip(WANT, segs[-6:]):
    x = a[s + rate // 50:e - rate // 50] - a[s:e].mean(); f = np.abs(np.fft.rfft(x * np.hanning(len(x)))); k = int(f[5:].argmax()) + 5
    got = k * rate / len(x); near = lambda n: f[int(k * n) - 5:int(k * n) + 9].max() / f[k] if k * n < len(f) - 9 else 0
    h = [near(n) for n in (2, 3, 5, 7)]
    print("    %-20s %6.1f Hz, overtones %s, %.2f s" % (name, got, " ".join("%.3f" % z for z in h), (e - s) / rate))
    if abs(got - hz) > 6 or any(abs(p - q) > .05 for p, q in zip(h[:3], over[:3])): bad.append(name)
sys.exit(print("   ", bad) or bool(bad))
PY
	say $? "tones"
	# a digital joystick's hat and buttons type keys, one is chosen in the program, and its speed is remembered (dos/pad.c)
	mkdir -p build/test-dos/p
	PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl -q -bt=dos -ms -0 -w0 dos/test/pad.c -fo=build/test-dos/pad.o -fe=build/test-dos/p/PAD.EXE || exit 1
	BOOT=movejoy timeout 150 tests/dos.py pad build/test-dos/p wait:36 "type:pad 12" wait:3 key:ctrl-f11 wait:1 key:ctrl-f10 wait:1 key:x "until:pad done" \
		wait:1 "type:pad 12" wait:20 > build/test-dos/pad.out
	for f in PAD.TXT GEM4X86.CFG; do mtype -i build/test-dos/pad.img@@1048576 ::$f 2> /dev/null | tr -d '\r'; done > build/test-dos/pad.txt
	python3 - <<'PY'
import re, sys
t = open("build/test-dos/pad.txt").read(); log = open("build/test-dos/pad.log", encoding="latin-1").read(); l = t.splitlines()
one, two = (set(x.split()) for x in l[:2]); cfg = dict(x.split() for x in l[2:] if not x.startswith(";"))
std = {"48", "4d", "50", "4b", "39", "0f", "19"}; keys = {"hat-up": "48", "hat-right": "4d", "hat-down": "50", "hat-left": "4b", "button-5": "39", "button-7": "0f", "button-9": "19", "button-3": None}
x = [k for k, v in cfg.items() if v == "x"]
bad = []
if len(x) != 1: bad.append("chosen: %s" % x)
if not cfg.get("speed", "").isdigit(): bad.append("speed")
if "speed %s, remembered" % cfg.get("speed") not in log: bad.append("speed not used")
if len(std - one - {"19"}) > 1: bad.append("first %s" % sorted(one))
if "2d" not in two or (x and keys.get(x[0]) in two): bad.append("second %s" % sorted(two))
sys.exit(print("   ", x, cfg.get("speed"), sorted(two), bad) or bool(bad))
PY
	say $? "the joystick's hat and buttons as keys, and a remembered speed"
	# the CD interface, with a disc that is an image with sound tracks (.CUE)
	if [ -d "${TOSX86_SDK:-$PWD/../tosx86-sdk}/build" ] && command -v genisoimage > /dev/null; then
		rm -rf build/test-dos/cd; mkdir -p build/test-dos/cd build/test-cd
		[ -f build/test-cd/one.iso ] || { make -s build/apps64/HELLO.PRG; python3 tests/cd/mkcd.py build/test-cd; }
		PATH=${TOSX86_SDK:-$PWD/../tosx86-sdk}/bin:$PATH i386-tos-gcc -O2 -w -o build/test-dos/cd/CDIN.TOS tests/cd/cdin.c > /dev/null || exit 1
		PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl -q -bt=dos -ml -0 -w0 dos/test/mscdex.c -fo=build/test-dos/mscdex.o \
			-fe=build/test-dos/cd/CDDOS.EXE || exit 1
		python3 - <<'PY'
import numpy as np, struct
t = np.arange(88200) / 44100
tone = lambda l, r: np.stack([9000 * np.sin(2 * np.pi * l * t), 9000 * np.sin(2 * np.pi * r * t)], 1).astype("<i2").tobytes()
D = "build/test-dos/cd/"
open(D + "TR.ISO", "wb").write(open("build/test-cd/one.iso", "rb").read())
open(D + "TWO.RAW", "wb").write(tone(500, 700))
w = tone(900, 1300)
open(D + "THREE.WAV", "wb").write(b"RIFF" + struct.pack("<I", len(w) + 36) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, 44100, 176400, 4, 16) + b"data" + struct.pack("<I", len(w)) + w)
open(D + "TR.CUE", "w", newline="\r\n").write('FILE "TR.ISO" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\nFILE "TWO.RAW" BINARY\n'
    '  TRACK 02 AUDIO\n    INDEX 02 00:00:00\nFILE "THREE.WAV" WAVE\n  TRACK 03 AUDIO\n    INDEX 01 00:00:00\n')
PY
		WAV=build/test-dos/cd.wav timeout 100 tests/dos.py cd build/test-dos/cd "type:cdin.tos" "until:cd 4" type:cddos wait:12 > /dev/null
		mtype -i build/test-dos/cd.img@@1048576 ::OUT.TXT | tr -d '\r' > build/test-dos/cd.txt
		diff dos/test/mscdex.txt build/test-dos/cd.txt; say $? "CD interface"
		python3 - <<'PY'
import struct, sys
import numpy as np
b = open("build/test-dos/cd.wav", "rb").read(); rate = struct.unpack("<I", b[24:28])[0]
a = np.frombuffer(b[44:44 + (len(b) - 44) // 4 * 4], "<i2").reshape(-1, 2).astype(int)
w = rate // 50; m = a[:len(a) // w * w].reshape(-1, w, 2); loud = np.abs(m).max(1).min(1) > 1000
segs, s = [], None
for i, l in enumerate(list(loud) + [False]):
    if l and s is None: s = i
    if not l and s is not None:
        if i - s > 10: segs.append((s * w, i * w))
        s = None
bad = [] if len(segs) == 3 else ["%d sounds, not 3" % len(segs)]
for (l, r, sec), (s, e) in zip([(500, 700, 2.0), (900, 1300, .77), (900, 1300, .55)], segs):
    got = []
    for c in (0, 1):
        x = a[s + w:e - w, c]; f = np.abs(np.fft.rfft(x * np.hanning(len(x)))); k = int(f.argmax()); got.append(k * rate / len(x))
        q = rate // 4; side = []                # a quarter of a second at a time: the emulator may slip once
        for i in range(0, len(x) - q + 1, q):
            g = np.abs(np.fft.rfft(x[i:i + q] * np.hanning(q))); j = int(g.argmax()); top = g[j]; g[max(0, j - 6):j + 7] = 0; side.append(g.max() / top)
        if np.median(side) > .01: bad.append("not clean at %d Hz" % got[-1])
    print("    left %6.1f Hz, right %6.1f Hz, %.2f s" % (*got, (e - s) / rate))
    if abs(got[0] - l) > 4 or abs(got[1] - r) > 4 or abs((e - s) / rate - sec) > .15: bad.append("wrong")
sys.exit(print("   ", bad) or bool(bad))
PY
		say $? "CD sound"
	fi
	mkdir -p build/test-dos/m
	PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl -q -bt=dos -ml -2 -w0 dos/test/xmstest.c -fo=build/test-dos/xmstest.o \
		-fe=build/test-dos/m/XMSTEST.EXE || exit 1
	timeout 100 tests/dos.py xms build/test-dos/m type:xmstest wait:5 > /dev/null
	mtype -i build/test-dos/xms.img@@1048576 ::OUT.TXT | tr -d '\r' > build/test-dos/xms.txt
	diff dos/test/xmstest.txt build/test-dos/xms.txt; say $? "XMS and EMS (as DOSBox)"
	if [ -f "$WATCOM/binw/dos4gw.exe" ]; then
		mkdir -p build/test-dos/e; cp "$WATCOM/binw/dos4gw.exe" build/test-dos/e/DOS4GW.EXE
		PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl386 -q -bt=dos -l=dos4g -w0 dos/test/exttest.c \
			-fo=build/test-dos/exttest.o -fe=build/test-dos/e/EXTTEST.EXE || exit 1
		timeout 100 tests/dos.py ext build/test-dos/e type:exttest wait:9 "type:echo over" until:over > /dev/null
		mtype -i build/test-dos/ext.img@@1048576 ::OUT.TXT | tr -d '\r' > build/test-dos/ext.txt
		diff dos/test/exttest.txt build/test-dos/ext.txt; say $? "32-bit program on DOS/4GW (as DOSBox)"
	fi
else echo "SKIP dos-calls: no Open Watcom"; fi
if [ -f "$GACS/build/dos/GACS.EXE" ] && ls "$GACS"/data/*.DAT > /dev/null 2>&1; then
	rm -rf build/test-dos/g; mkdir -p build/test-dos/g/DATA
	cp "$GACS/build/dos/GACS.EXE" build/test-dos/g/; cp "$GACS"/data/*.DAT build/test-dos/g/DATA/
	# on the VGA card itself, and (nodosvga) drawn on TOS's screen
	for how in "8 card" "32 drawn"; do
		set -- $how
		DEPTH=$1 BOOT="gem $([ $2 = drawn ] && echo nodosvga)" timeout 100 tests/dos.py gacs$1 build/test-dos/g at:46,95 double: wait:3 shot:0 \
			at:282,95 double: wait:4 text:gg wait:1 shot:1 text:q wait:3 key:spc wait:2 at:300,430 wait:1 shot:2 > /dev/null
		python3 - $how <<'PY'
import sys
from PIL import Image
d, how = sys.argv[1:]
i = lambda n: Image.open(f"build/test-dos/gacs{d}-{n}.png").convert("RGB")
a, b, c = i(0), i(1), i(2)
w, top = (9, 0) if how == "card" else (8, 40)
lit = lambda row, x0, x1: sum(b.getpixel((x, y)) != (0, 0, 0) for x in range(x0 * w, x1 * w) for y in range(top + 16 * row, top + 16 + 16 * row))
# the title bar is grey, the "Weapons" line is there, and "Weapon added."; back on the desktop nothing is left of it
ok = b.size == ((720, 400) if how == "card" else (640, 480)) and b.getpixel((2, top + 2)) in ((168,) * 3, (170,) * 3)
ok = ok and lit(13, 2, 9) > 80 and lit(22, 2, 15) > 150 and lit(23, 0, 80) == 0
same = sum(a.getpixel((x, y)) != c.getpixel((x, y)) for x in range(0, 640, 2) for y in range(20, 420, 2))
print("   ", b.size, b.getpixel((2, top + 2)), lit(13, 2, 9), lit(22, 2, 15), lit(23, 0, 80), "changed on the desktop:", same)
sys.exit(not (ok and same < 700))
PY
		say $? "gacs, $1 bpp, from the desktop, $2"
	done
else echo "SKIP dos-gacs: not there"; fi
exit $((fails > 0))
