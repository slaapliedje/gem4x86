#!/bin/bash
# tests/gotek.sh: GOTEK.APP (apps/gotek), built to use an image of a USB stick instead of a real Gotek: on
# FAT16 and FAT32 it goes into a folder and chooses three disks; the slot file must point at them, latest
# first, and nothing else on the stick may change. With a list of folders from before, and an image that is
# gone since, it must choose nothing. XGEM is needed. make test-gotek.
set -u
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk} XGEM=${XGEM:-$PWD/third_party/xgem} D=build/test-gotek
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
if [ ! -d "$XGEM/src" ] || [ ! -d "$SDK/build" ]; then echo "SKIP gotek: no XGEM or no SDK"; exit 0; fi
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
mkdir -p $D/app $D/app2
i386-tos-gcc -O2 -w -DTEST -o $D/app/GOTEK.APP apps/gotek/gotek.c apps/gotek/stick.c -lgem > /dev/null || { echo "FAIL gotek: it does not build"; exit 1; }
make -s -C "$XGEM" pc > $D/xgem.log 2>&1 || { echo "FAIL gotek: XGEM does not build"; exit 1; }
fails=0
result() { if [ "$2" = 0 ]; then echo "PASS gotek $1"; else echo "FAIL gotek $1: $3"; fails=$((fails + 1)); fi; }
run() { # name, stick, directory of the program, actions
	local a=$D/$1.c; mkdir -p "$a/XGEM"
	cp "$XGEM"/dist/PC/XGEM/*.{PRG,APP} "$a/XGEM/"; cp "$2" "$a/STICK.IMG"
	printf 'shell=C:\\XGEM\\XDESK.APP\r\nworkspace=8192,,,Main,tos4\r\nrun=1,C:\\APP\\GOTEK.APP\r\n' > "$a/XGEM/XGEM.CNF"
	# (Ctrl-Q: the image is a file here, and written when it is closed)
	ACC=$a DEPTH=16 BOOT="mint xgem" WAIT=12 timeout 150 tests/gem68.py "gotek-$1" "$3" NONE.PRG "${@:4}" key:ctrl-q wait:2 > /dev/null 2>&1
	mcopy -o -n -i "build/test-m68k/gem/gotek-$1.img@@1048576" ::STICK.IMG "$D/$1.after" 2>/dev/null
	python3 tests/gotek/stick.py check "$D/$1.after" "$2" > "$D/$1.txt" 2>&1
}
go="move:560,440 click wait:1 type:w wait:1 key:ret wait:1 key:down key:down key:ret wait:1"     # \W\Word Perfect 5.1
for b in 16 32; do
	python3 tests/gotek/stick.py make $D/s$b.img $b || exit 1
	run fat$b $D/s$b.img $D/app $go key:down key:ret wait:2 key:ret wait:1 key:down key:down key:ret wait:2 key:ret wait:1 \
		key:up key:ret wait:2 key:ret wait:1 shot:a
	W="W/Word Perfect 5.1/disk"
	{ echo "* 1 img 737280 disk02 - Program 1 = ${W}02 - Program 1.img"
	  echo "  2 img 737280 disk03 - Program 2 = ${W}03 - Program 2.img"
	  echo "  3 img 737280 disk01 - Install, Learn, Utilities 1 = ${W}01 - Install, Learn, Utilities 1.img"
	  echo "only the slot file was written"; } | cmp -s - $D/fat$b.txt && fsck.fat -n $D/fat$b.after > $D/fat$b.fsck 2>&1 ||
		grep -q "only has\|but has only" $D/fat$b.fsck
	result "three disks chosen on FAT$b" $? "$D/fat$b.txt"
done
mcopy -o -n -i build/test-m68k/gem/gotek-fat16.img@@1048576 ::APP/GOTEK.DIR $D/app2/ 2>/dev/null; cp $D/app/GOTEK.APP $D/app2/
cp $D/s16.img $D/gone.img; mdel -i $D/gone.img '::W/Word Perfect 5.1/disk01*'
run gone $D/gone.img $D/app2 $go key:down key:ret wait:2 shot:a key:ret wait:1
[ -s $D/app2/GOTEK.DIR ] && cmp -s $D/gone.after $D/gone.img; result "an image that is gone" $? "$D/gone.after, build/test-m68k/gem/gotek-gone-a.png"
exit $((fails > 0))
