#!/bin/bash
# tests/xgem.sh: gem4x86 with XGEM as its AES, VDI and desktop (boot word xgem),
# i386, 16-bit colour, memory protection on. XGEM is Frank Bullen's, its PC
# version from $XGEM (make pc there, with the SDK). Run from the project root.
#   desktop    a drive's window opens, and a second workspace is another picture
#   drag       that screen pulled down shows the first one above it
#   modes      Set Video opens an 800x600 screen, the display follows, and back
#   menus      sliding from menu to menu leaves nothing of the earlier ones behind
#   fsel       the file selector gives names back as Atari's does: kept, typed, clicked; long ones to those who know them;
#              a GDOS of a gdos= line is there; "either button" gives one event a click
#   submenus   menu_attach: two levels deep, and what appl_getinfo and objc_sysvar say
#   toolbar    a window with a toolbar: clicked, moved, iconified; a file dropped on it from
#              the desktop arrives (drag and drop), and the desktop looks again when told to
#   shortcuts  a Control key of XDESK.INF's (KEY=) does what its menu item does
#   fullscreen a DOS program (dos/test/gfxtest.c, with Open Watcom) has the card, and gives it back
#   stscreen   a 68000 program that asks for an ST's screen (own68k.c, with m68k-atari-mint-gcc) gets one
#              of its own: keys arrive, Ctrl+Alt+1 and 2 switch, Ctrl+Alt and the mouse pull it down
#              (the program doesn't see that button), and it goes when the program ends
#   protect    BAD.PRG writes into GOOD.PRG's memory after 4000 AES calls: the
#              kernel ends it, GOOD's block is as it was, the desktop lives on
set -u
XGEM=${XGEM:-$PWD/third_party/xgem}
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk}
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
if [ ! -d "$XGEM/src" ] || [ ! -d "$SDK/build" ]; then
	echo "SKIP xgem: no XGEM in $XGEM or no SDK in $SDK"; exit 0
fi
out=build/test-xgem
mkdir -p $out/a/XGEM $out/b/XGEM $out/b/PAIR $out/none
make -s -C "$XGEM" pc > $out/build.log 2>&1 || { echo "FAIL xgem: it does not build"; exit 1; }
i386-tos-gcc -O2 -DGOOD -o $out/b/PAIR/GOOD.PRG tests/xgem/pair.c -lgem > /dev/null || exit 1
i386-tos-gcc -O2 -o $out/b/PAIR/BAD.PRG tests/xgem/pair.c -lgem > /dev/null || exit 1
echo x > $out/none/X.TXT
printf 'shell=C:\\XGEM\\XDESK.APP\r\nworkspace=8192,0,0,Main,tos4\r\nworkspace=8192,0,0,Amiga,amiga13\r\ndesktops=all\r\n' > $out/a/XGEM/XGEM.CNF
cp $out/a/XGEM/XGEM.CNF $out/b/XGEM/XGEM.CNF
printf 'run=1,C:\\PAIR\\GOOD.PRG\r\nrun=1,C:\\PAIR\\BAD.PRG\r\n' >> $out/b/XGEM/XGEM.CNF
cp "$XGEM"/dist/PC/XGEM/* $out/a/XGEM/
cp "$XGEM"/dist/PC/XGEM/* $out/b/XGEM/
export DEPTH=16 BOOT="mint xgem"
fails=0
result() { if [ "$2" = 0 ]; then echo "PASS xgem-$1"; else echo "FAIL xgem-$1: $3"; fails=$((fails + 1)); fi; }

ACC=$out/a WAIT=9 timeout 100 tests/gem68.py xgem-a $out/none NONE.PRG move:45,95 click:2 wait:2 move:560,300 click \
	shot:0 move:45,45 click:2 wait:3 move:560,300 shot:1 key:ctrl-alt-2 wait:2 move:480,300 move:480,8 shot:2 wait:1 \
	slow:480,240 wait:2 shot:3 >/dev/null 2>&1 &
mkdir -p $out/c/XGEM
cp "$XGEM"/dist/PC/XGEM/* $out/c/XGEM/
printf 'shell=C:\\XGEM\\XDESK.APP\r\nworkspace=8192,0,0,Main,tos4\r\ndesktops=all\r\n' > $out/c/XGEM/XGEM.CNF
ACC=$out/c WAIT=9 timeout 100 tests/gem68.py xgem-c $out/none NONE.PRG move:560,300 click wait:1 shot:0 move:195,8 wait:2 \
	move:195,154 click wait:2 move:451,254 click wait:1 move:224,287 click wait:5 shot:1 key:ctrl-alt-1 wait:4 \
	move:560,300 wait:1 shot:2 move:195,8 wait:1 move:90,8 wait:1 shot:3 >/dev/null 2>&1 &
mkdir -p $out/d/XGEM $out/fsel
cp "$XGEM"/dist/PC/XGEM/* $out/d/XGEM/
i386-tos-gcc -O2 -o $out/fsel/FSEL.PRG tests/xgem/fsel.c -lgem > /dev/null || exit 1
for f in ALPHA.TXT LONGNAME.C NOEXT "A letter to grandmother.doc"; do echo x > "$out/fsel/$f"; done
printf 'shell=C:\\XGEM\\XDESK.APP\r\nworkspace=8192,0,0,Main,tos4\r\nrun=1,C:\\APP\\FSEL.PRG\r\n' > $out/d/XGEM/XGEM.CNF
if [ -f build/xgdos/i386/XGDOS.PRG ]; then
	mkdir -p $out/d/GDOS; cp build/xgdos/i386/XGDOS.PRG $out/d/GDOS/
	printf 'gdos=C:\\GDOS\\XGDOS.PRG\r\n' >> $out/d/XGEM/XGEM.CNF
	gdos=there
else gdos=none; fi
ACC=$out/d WAIT=12 timeout 100 tests/gem68.py xgem-d $out/fsel NONE.PRG move:560,440 wait:1 key:ret wait:2 type:ab.txt \
	wait:1 key:ret wait:2 move:250,199 click wait:2 shot:0 key:ret wait:2 move:250,151 click wait:1 key:ret wait:2 click wait:1 shot:1 key:ret wait:1 click wait:1 click wait:6 >/dev/null 2>&1 &
for t in e:SUBM f:TOOL; do
	d=${t%%:*} p=${t#*:}
	mkdir -p $out/$d/XGEM $out/$p
	cp "$XGEM"/dist/PC/XGEM/* $out/$d/XGEM/
	i386-tos-gcc -O2 -w -o $out/$p/$p.PRG tests/xgem/${p,,}.c -lgem > /dev/null || exit 1
	printf 'shell=C:\\XGEM\\XDESK.APP\r\nworkspace=8192,0,0,Main,tos4\r\nrun=1,C:\\APP\\'$p'.PRG\r\n' > $out/$d/XGEM/XGEM.CNF
done
CORNER=low ACC=$out/e WAIT=12 timeout 100 tests/gem68.py xgem-e $out/SUBM NONE.PRG move:95,8 wait:1 move:100,27 wait:1 \
	move:200,27 wait:0.3 move:250,60 wait:1 move:380,76 wait:1 click wait:1 move:300,300 wait:0.5 move:95,8 wait:1 move:100,27 \
	wait:1 move:230,43 click wait:1 move:300,300 move:95,8 wait:1 move:100,44 click wait:2 >/dev/null 2>&1 &
CORNER=low ACC=$out/f WAIT=12 timeout 100 tests/gem68.py xgem-f $out/TOOL NONE.PRG move:245,150 click wait:1 move:300,107 \
	slow:260,157 wait:1 move:46,95 click:2 wait:2 shot:0 move:283,90 wait:1 slow:490,300 wait:4 shot:1 move:500,151 click wait:1 \
	move:191,151 click wait:1 move:47,440 click:2 wait:1 move:175,151 wait:1 click wait:2 >/dev/null 2>&1 &
mkdir -p $out/g/XGEM
cp $out/a/XGEM/* $out/g/XGEM/
printf 'KEY=3,6,G\r\nPREF=1,1,1\r\n' > $out/g/XGEM/XDESK.INF
CORNER=low ACC=$out/g WAIT=9 timeout 100 tests/gem68.py xgem-g $out/none NONE.PRG shot:0 key:ctrl-g wait:2 shot:1 key:ret wait:2 \
	shot:2 >/dev/null 2>&1 &
WATCOM=${WATCOM:-/opt/watcom}
if [ -x "$WATCOM/binl64/wcl" ]; then
	mkdir -p $out/h/XGEM $out/dos
	cp $out/a/XGEM/* $out/h/XGEM/
	printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' 'run=1,C:\APP\GFXTEST.EXE' > $out/h/XGEM/XGEM.CNF
	WATCOM=$WATCOM PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h wcl -q -bt=dos -ml -0 -w0 dos/test/gfxtest.c -fo=$out/gfxtest.o \
		-fe=$out/dos/GFXTEST.EXE || exit 1
	CORNER=low ACC=$out/h WAIT=12 timeout 100 tests/gem68.py xgem-h $out/dos NONE.PRG wait:2 shot:0 key:a wait:2 key:b key:c \
		wait:2 key:d wait:3 shot:1 key:ret wait:3 shot:2 >/dev/null 2>&1 &
fi
if command -v m68k-atari-mint-gcc > /dev/null; then
	mkdir -p $out/i/XGEM $out/st
	cp "$XGEM"/dist/PC/XGEM/* $out/i/XGEM/
	printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' 'run=1,C:\APP\OWN68K.PRG' > $out/i/XGEM/XGEM.CNF
	m68k-atari-mint-gcc -O2 -std=gnu99 -o $out/st/OWN68K.PRG tests/xgem/own68k.c -lgem || exit 1
	# (QEMU holds the first key for the time given, then the second)
	CORNER=low ACC=$out/i WAIT=12 timeout 120 tests/gem68.py xgem-i $out/st NONE.PRG wait:2 key:b wait:1 shot:0 key:ctrl-alt-1 \
		wait:2 shot:1 key:ctrl-alt-2 wait:1 move:300,60 "key:ctrl-alt 4000" wait:4.2 slow:300,250 wait:8 shot:2 \
		key:q wait:3 shot:3 >/dev/null 2>&1 &
fi
ACC=$out/b WAIT=12 timeout 100 tests/gem68.py xgem-b $out/none NONE.PRG shot:1 >/dev/null 2>&1 &
wait
python3 - <<'EOF' > $out/look.txt
from PIL import Image
d = 'build/test-m68k/gem/xgem-a-%d.png'
try:
    im = [Image.open(d % i).convert('RGB') for i in range(4)]
except OSError:
    raise SystemExit
def differ(a, b, box):
    a, b = a.crop(box).tobytes(), b.crop(box).tobytes()
    return sum(a[i:i + 3] != b[i:i + 3] for i in range(0, len(a), 3))
W, H = im[0].size
if differ(im[0], im[1], (20, 40, 440, 340)) > 20000 and differ(im[1], im[2], (0, 20, W, H)) > W * H // 2:
    print('desktop')
# above the dragged screen the first workspace, below it the second one, 232 lines down
if differ(im[3], im[1], (0, 0, W, 220)) < 300 and \
   differ(im[3].crop((0, 260, W, H)), im[2].crop((0, 28, W, H - 232)), (0, 0, W, H - 260)) < 300:
    print('drag')
try:
    im = [Image.open('build/test-m68k/gem/xgem-c-%d.png' % i).convert('RGB') for i in range(3)]
except OSError:
    raise SystemExit
# the larger screen has its icons at its own right edge, and the first one comes back as it was
if [i.size for i in im] == [(640, 480), (800, 600), (640, 480)] and \
   differ(im[1], im[0], (0, 20, 500, 400)) < 300 and len(im[1].crop((700, 480, 800, 600)).getcolors(12000)) > 3 and \
   differ(im[0], im[2], (0, 0, 640, 480)) < 300:
    print('modes')
# the Options menu was open before the File menu: no trace of it to the right of that
try:
    m = Image.open('build/test-m68k/gem/xgem-c-3.png').convert('RGB')
except OSError:
    raise SystemExit
if differ(m, im[0], (300, 20, 480, 340)) == 0 and differ(m, im[0], (72, 20, 200, 120)) > 1000:
    print('menus')
# the desktop's window counts one file more
try:
    im = [Image.open('build/test-m68k/gem/xgem-f-%d.png' % i).convert('RGB') for i in range(2)]
except OSError:
    raise SystemExit
if differ(im[0], im[1], (20, 58, 300, 74)) > 5:
    print('toolbar')
# Set Preferences came up in the middle, and went
try:
    im = [Image.open('build/test-m68k/gem/xgem-g-%d.png' % i).convert('RGB') for i in range(3)]
except OSError:
    raise SystemExit
if differ(im[0], im[1], (200, 180, 440, 300)) > 15000 and differ(im[0], im[2], (100, 100, 540, 400)) < 300:
    print('shortcuts')
# the bars and the blue; the desktop; the desktop over the bars, 190 lines down; the desktop
try:
    im = [Image.open('build/test-m68k/gem/xgem-i-%d.png' % i).convert('RGB') for i in range(4)]
    near = lambda i, x, y, c: max(abs(a - b) for a, b in zip(im[i].getpixel((x, y)), c)) <= 8
    top = (im[0].size[1] - 400) // 2
    def bars(i, y): return all(near(i, x, y, c) for x, c in ((80, (255, 0, 0)), (112, (0, 255, 0)), (176, (255, 255, 0)), (303, (255, 255, 255))))
    ok = bars(0, top + 50) and near(0, 300, top + 300, (0, 0, 255)) and im[1].getpixel((640 - 5, 5)) != (0, 0, 0)
    ok = ok and differ(im[1], im[3], (0, 0, 640, 480)) < 700 and differ(im[1], im[2], (0, 0, 640, 190)) < 700
    ok = ok and bars(2, 253) and not bars(1, top + 50) and not near(0, 16, top + 395, (255, 0, 0))
    ok = ok and im[2].getpixel((16, 190 + 5)) == (0, 0, 0)
    if ok:
        print('stscreen')
except OSError:
    pass
# mode 13h's pattern, 640 x 400; text; the desktop again
try:
    im = [Image.open('build/test-m68k/gem/xgem-h-%d.png' % i).convert('RGB') for i in range(3)]
    base = Image.open('build/test-m68k/gem/xgem-g-0.png').convert('RGB')
except OSError:
    raise SystemExit
c = lambda v: (v // 4 * 255 // 63, (63 - v // 4) * 255 // 63, (v % 64) * 255 // 63)
ok = im[0].size == (640, 400) and im[1].size[1] == 400 and im[2].size == (640, 480)
ok = ok and all(max(abs(a - b) for a, b in zip(im[0].getpixel((2 * x, 2 * y)), c((x ^ y) & 255))) <= 6
                for x in range(0, 320, 9) for y in range(0, 200, 7))
if ok and differ(im[2], base, (0, 0, 640, 480)) < 700:
    print('fullscreen')
EOF
for t in desktop drag modes menus; do
	grep -q "^$t" $out/look.txt; result $t $? "see build/test-m68k/gem/xgem-[ac]-*.png"
done
got=$(mtype -i build/test-m68k/gem/xgem-d.img@@1048576 ::FSEL.TXT 2>/dev/null | tr -d '\r' | tr '\n' ' ')
[ "$got" = "as it was [UNTITLED.DOC] 1 typed [AB.TXT] 1 clicked [LONGNAME.C] 1 short [ALETTE~1.DOC] 1 long [A letter to grandmother.doc] 1 vq_gdos $gdos clicks 2 " ]; result fsel $? "$got"
log() { mtype -i build/test-m68k/gem/$1.img@@1048576 ::$2.LOG 2>/dev/null | tr -d '\r'; }
log xgem-e SUBM > $out/subm.txt
[ "$(grep -c ^PASS $out/subm.txt)" = 10 ] && ! grep -q ^FAIL $out/subm.txt &&
	[ "$(grep ^MENU $out/subm.txt | cut -d' ' -f5-7 | tr '\n' ' ')" = "2 tree sub2 3 tree sub1 17 tree menu " ]
result submenus $? $out/subm.txt
log xgem-f TOOL > $out/tool.txt
[ "$(grep -c ^PASS $out/tool.txt)" = 4 ] && grep -q '^TOOLBAR window ok object 1 clicks 1' $out/tool.txt &&
	grep -q '^MOVED bar at 168 179 work at 204' $out/tool.txt && grep -q '^ICON work 4' $out/tool.txt &&
	grep -q '^DROP type ARGS, .* data \[C:.B2OUT.TXT\]' $out/tool.txt && grep -q ^toolbar $out/look.txt
result toolbar $? $out/tool.txt
grep -q ^shortcuts $out/look.txt; result shortcuts $? "see build/test-m68k/gem/xgem-g-*.png"
[ -x "$WATCOM/binl64/wcl" ] && { grep -q ^fullscreen $out/look.txt; result fullscreen $? "see build/test-m68k/gem/xgem-h-*.png"; }
command -v m68k-atari-mint-gcc > /dev/null && { grep -q ^stscreen $out/look.txt; result stscreen $? "see build/test-m68k/gem/xgem-i-*.png"; }
# every kind of object with every 3D flag: as a Falcon's AES draws them, to the pixel (the sums are of its pictures)
mkdir -p $out/OBJS; PATH=$SDK/bin:$PATH i386-tos-gcc -O1 -w -o $out/OBJS/OBJS.PRG tests/xgem/objs.c -lgem > /dev/null
LEAST=4 timeout 100 tests/gem68.py xgem-j $out/OBJS OBJS.PRG wait:4 shot:0 key:spc wait:1 key:spc wait:1 key:spc wait:1 key:spc wait:1 key:spc wait:1 shot:5 > /dev/null 2>&1
got=$(python3 - <<'PY'
import zlib
from PIL import Image
for i in (0, 5):
    im = Image.open("build/test-m68k/gem/xgem-j-%d.png" % i).convert("RGB").crop((16, 36, 624, 464))
    print("%08x" % zlib.crc32(bytes((p[0] >> 5) * 64 + (p[1] >> 5) * 8 + (p[2] >> 5) & 255 for p in im.getdata())))
PY
)
[ "$(echo $got)" = "0c49a82d d57f88ed" ]; result objects $? "see build/test-m68k/gem/xgem-j-*.png ($(echo $got))"
mtype -i build/test-m68k/gem/xgem-b.img@@1048576 ::PAIR.TXT 2>/dev/null | tr -d '\r' > $out/pair.txt
grep -q '^BAD: writing' $out/pair.txt && ! grep -q '^BAD: it let me' $out/pair.txt &&
	grep -q '^GOOD: my block is as it was' $out/pair.txt &&
	grep -aq '(BAD): exception 14' build/test-m68k/gem/xgem-b.log
result protect $? "$(tr '\n' ' ' < $out/pair.txt)"
exit $((fails > 0))
