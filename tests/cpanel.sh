#!/bin/bash
# tests/cpanel.sh: the control panel (apps/cpanel, from $GEM4XE) as XGEM's accessory, i386. Its Sound module is opened,
# System pulled to a half, tried before and after, saved; and the next start has it again. Its Network module, in a
# network of our own (tests/cpanel/lan.py): a fixed address is typed, the clock is set from a time server, both saved,
# and the next start has them again. make test-cpanel.
set -u
cd "$(dirname "$0")/.."
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk} XGEM=${XGEM:-$PWD/third_party/xgem}
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
[ -d "$SDK/build" ] && [ -f "$XGEM/dist/PC/XGEM/XGEM.PRG" ] || { echo "SKIP cpanel: no SDK or XGEM"; exit 0; }
apps/cpanel/build.sh > build/cpanel.txt 2>&1 || { echo "FAIL cpanel builds: build/cpanel.txt"; exit 1; }
D=build/test-cpanel; rm -rf $D; mkdir -p $D/root/XGEM $D/root/CPX $D/app
cp "$XGEM"/dist/PC/XGEM/*.{PRG,APP} $D/root/XGEM/; cp build/cpanel/CPANEL.* $D/root/; cp build/cpanel/CPX/SOUND.CPX $D/root/CPX/
printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' 'run=1,C:\APP\OPEN.PRG' 'run=1,C:\CPANEL.ACC' > $D/root/XGEM/XGEM.CNF
i386-tos-gcc -O2 -w -o $D/app/OPEN.PRG tests/cpanel/open.c -lgem > /dev/null || exit 1
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
export CORNER=low DEPTH=16 BOOT="mint xgem" WAIT=12
fails=0
say() { if [ "$1" = 0 ]; then echo "PASS cpanel $2"; else echo "FAIL cpanel $2"; fails=$((fails + 1)); fi; }
ACC=$D/root WAV=$PWD/$D/s.wav timeout 200 python3 tests/gem68.py cpanel1 $D/app NONE.PRG wait:9 shot:l move:330,202 click:2 wait:3 move:223,343 click wait:2 \
	move:374,224 drag:330,224 wait:1 move:223,343 click wait:2 move:283,343 click wait:2 shot:a > /dev/null 2>&1
[ "$(python3 -I -c "
from PIL import Image
print(Image.open('build/test-m68k/gem/cpanel1-l.png').convert('RGB').crop((200,180,280,205)).getcolors().__len__() > 1)")" = True ]; say $? "the list shows its icons"
mcopy -o -i build/test-m68k/gem/cpanel1.img@@1048576 ::CPX/SOUND.CFG $D/root/CPX/SOUND.CFG 2>/dev/null
[ "$(head -c 6 $D/root/CPX/SOUND.CFG 2>/dev/null | xxd -p)" = 016432646464 ]; say $? "a slider is pulled, and saved"
python3 - $D/s.wav <<'PY'
import struct, sys
import numpy as np
b = open(sys.argv[1], "rb").read(); r = struct.unpack("<I", b[24:28])[0]
a = np.abs(np.frombuffer(b[44:44 + (len(b) - 44) // 4 * 4], "<i2").reshape(-1, 2)[:, 0].astype(int)); w = r // 20
m = a[:len(a) // w * w].reshape(-1, w).max(1); t, s = [], None
for i, v in enumerate(list(m) + [0]):
    if v > 60 and s is None: s = i
    if v <= 60 and s is not None:
        if i - s > 2: t.append(m[s:i].max())
        s = None
print("    loudest:", *t); sys.exit(not (len(t) >= 2 and abs(t[-1] / t[-2] - .25) < .02))
PY
say $? "at a half the tone is a quarter as strong"
ACC=$D/root timeout 200 python3 tests/gem68.py cpanel2 $D/app NONE.PRG wait:6 move:330,202 click:2 wait:3 move:283,343 wait:1 shot:a > /dev/null 2>&1
python3 - <<'PY'
import sys
from PIL import Image
a, b = (Image.open("build/test-m68k/gem/cpanel%d-a.png" % n).convert("RGB").crop((195, 165, 445, 330)) for n in (1, 2))
sys.exit(a.tobytes() != b.tobytes())
PY
say $? "after a restart it is as it was"

cp build/cpanel/CPX/NETWORK.CPX $D/root/CPX/; rm -f $D/root/CPX/SOUND.*
i386-tos-gcc -O2 -w -o $D/app/CLOCK.PRG tests/cpanel/clock.c -lgem > /dev/null || exit 1
port=$((20000 + $$ % 20000)); python3 tests/cpanel/lan.py $port $((port + 1)) $D/lan.txt & lan=$!; trap 'kill $lan 2>/dev/null' EXIT
export NET=e1000 NETDEV="dgram,local.type=inet,local.host=127.0.0.1,local.port=$((port + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$port" BOOT="mint xgem net"
less=$(printf 'click %.0s' {1..14})     # to UTC -7:00
back=$(printf 'key:backspace %.0s' {1..12})
ACC=$D/root timeout 200 python3 tests/gem68.py cpanel3 $D/app NONE.PRG wait:6 move:330,202 click:2 wait:3 shot:a move:367,223 click wait:1 key:backspace key:backspace \
	type:77 move:285,345 click wait:3 move:395,168 click wait:2 $back type:time.test move:365,191 click move:271,235 $less move:349,256 click \
	move:285,345 click wait:5 shot:b > /dev/null 2>&1
mcopy -o -i build/test-m68k/gem/cpanel3.img@@1048576 ::CPX/NETWORK.CFG $D/root/CPX/NETWORK.CFG 2>/dev/null
[ "$(head -c 33 $D/root/CPX/NETWORK.CFG 2>/dev/null | xxd -p -c 99)" = 01000000c0a84d4dffffff00c0a84d01c0a84d010103f20174696d652e74657374 ]
say $? "an address is typed, the clock switched on, and both saved"
grep -q '^time 192.168.77.77' $D/lan.txt; say $? "the time server is asked, from the new address"
sed -i 's/OPEN.PRG/CLOCK.PRG/; $!b' $D/root/XGEM/XGEM.CNF; cp $D/app/CLOCK.PRG $D/root/; sed -i 's/C:.APP.CLOCK/C:\\CLOCK/' $D/root/XGEM/XGEM.CNF
ACC=$D/root timeout 200 python3 tests/gem68.py cpanel4 $D/app NONE.PRG wait:16 shot:a > /dev/null 2>&1
got=$(mtype -i build/test-m68k/gem/cpanel4.img@@1048576 ::CLOCK.LOG 2>/dev/null | tr -d '\r'); echo "    $got"
[ "$got" = "192.168.77.77 fixed 1 state 3 2026-07-04 12:00 gemdos same" ]; say $? "after a restart both are there: noon in Denver, in summer"
# the Joystick module: a pretend stick (boot word movejoy, arch/pc/joy.c) that rests off the middle and goes round
rm -f $D/root/CPX/*; cp build/cpanel/CPX/JOYSTICK.CPX $D/root/CPX/; printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' 'run=1,C:\APP\OPEN.PRG' 'run=1,C:\CPANEL.ACC' > $D/root/XGEM/XGEM.CNF
unset NET NETDEV; export BOOT="mint xgem movejoy"
ACC=$D/root timeout 200 python3 tests/gem68.py cpanel-j $D/app NONE.PRG wait:4 move:330,202 click:2 wait:2 move:239,344 click wait:1 click wait:25 click wait:1 move:306,344 click wait:1 > /dev/null 2>&1
mcopy -o -i build/test-m68k/gem/cpanel-j.img@@1048576 ::CPX/JOYSTICK.CFG $D/root/CPX/JOYSTICK.CFG 2>/dev/null
[ "$(head -c 36 $D/root/CPX/JOYSTICK.CFG 2>/dev/null | xxd -p -c 99)" = 02000000000000000100000070fe3efe38ff3efe1e00ecff0f00ddffe0017c01f0007c01 ]; say $? "a joystick is calibrated, and that is saved"
rest() { python3 -I -c "
from PIL import Image
im=Image.open('build/test-m68k/gem/$1-a.png').convert('RGB').crop((199,185,292,278)); p=[(x,y) for x in range(93) for y in range(93) if im.getpixel((x,y))==(255,0,0)]
print(sum(x for x,_ in p)//len(p), sum(y for _,y in p)//len(p))"; }
ACC=$D/root timeout 200 python3 tests/gem68.py cpanel-k $D/app NONE.PRG wait:4 move:330,202 click:2 wait:2 move:430,300 shot:a > /dev/null 2>&1
rm $D/root/CPX/JOYSTICK.CFG
ACC=$D/root timeout 200 python3 tests/gem68.py cpanel-l $D/app NONE.PRG wait:4 move:330,202 click:2 wait:2 move:430,300 shot:a > /dev/null 2>&1
a=$(rest cpanel-k) b=$(rest cpanel-l); echo "    at rest: $a, uncalibrated $b"; [ "$a" = "46 46" ] && [ "$b" != "$a" ]; say $? "after a restart it still is"
# two of them, the second by USB (QEMU's tablet passes for one): chosen in the list, which is saved; then its button
QEMU_MORE="-device usb-ehci,id=u -device usb-tablet,bus=u.0" MOUSE=2 BOOT="mint xgem movejoy tabletjoy" ACC=$D/root timeout 200 python3 tests/gem68.py cpanel-m $D/app NONE.PRG wait:4 move:330,202 click:2 wait:2 \
	move:300,176 click wait:1 move:300,190 click wait:2 move:306,344 click wait:1 mon:mouse_set@3 mon:mouse_button@1 wait:1 shot:a mon:mouse_button@0 > /dev/null 2>&1
mcopy -o -i build/test-m68k/gem/cpanel-m.img@@1048576 ::CPX/JOYSTICK.CFG $D/two.cfg 2>/dev/null
[ "$(head -c 12 $D/two.cfg 2>/dev/null | xxd -p)" = 020000000100270601002706 ] && python3 -I -c "
import sys
from PIL import Image
im=Image.open('build/test-m68k/gem/cpanel-m-a.png').convert('RGB'); sys.exit(sum(im.getpixel((x,y))==(0,0,0) for x in range(358,374) for y in range(186,200))<120)"; say $? "of two controllers one is chosen, and shown"
# a game pad has a form of its own (boot word movepad: it goes round): two sticks, two triggers, and two of thirteen buttons down
BOOT="mint xgem movepad" ACC=$D/root timeout 200 python3 tests/gem68.py cpanel-p $D/app NONE.PRG wait:4 move:330,202 click:2 wait:2 move:430,310 shot:a > /dev/null 2>&1
python3 -I -c "
import sys
from PIL import Image
im=Image.open('build/test-m68k/gem/cpanel-p-a.png').convert('RGB'); red=lambda x0,y0,x1,y1: sum(im.getpixel((x,y))==(255,0,0) for x in range(x0,x1) for y in range(y0,y1))
down=sum(sum(im.getpixel((x,y))==(0,0,0) for x in range(bx,bx+17) for y in range(by,by+13))>110 for bx,by in [(359+20*c,223+17*r) for r in range(3) for c in range(4)]+[(419,198)])
print('    ',red(199,185,271,257),red(277,185,349,257),red(199,262,271,272)+red(277,262,349,272),down); sys.exit(not(30<red(199,185,271,257)<60 and 30<red(277,185,349,257)<60 and red(199,262,271,272)+red(277,262,349,272)>400 and down==2))"; say $? "a game pad is shown with both sticks, triggers and buttons"
exit $((fails > 0))
