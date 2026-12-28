#!/bin/bash
# tests/m68k.sh <i386|x32> [68k program and arguments]: unmodified 68000
# programs on gem4x86 (the 68k runner, m68k/). SHELL.PRG runs them from
# TEST.BAT; the console comes out on the log.
#   T68K.TOS      m68k/test/t68k.c, our own checks of the calls
#   FPU68K.TOS    every 68882 function; the output must be fpu68k.txt, which is
#                 a Falcon's with a 68882 (TOS 4.04 in Hatari)
#   GMDOSTST.TOS, INT_TEST.TOS  Hatari's GEMDOS and CPU tests, its binaries
#                 (skipped without $HATARI_SRC)
#   GEM68K.PRG    the AES and VDI (m68k/test/gem68k.c) on the desktop, at 8
#                 and 32 bpp; GEMX86.PRG is the same source built native
#   LINE68K.PRG   the Line-A calls; the pixels must be line68k.txt, a Falcon's
#   SCR68K.PRG    the ST screen (stage 4): its memory as on an ST, TOS 1.04
#   SPEC68K.PRG   48 colours a line, as Spectrum 512 makes them (tests/spec.py)
#   HOOK68K.PRG   timer, VBL, mouse and button hooks (passes on TOS 4.04 too)
#   ACC68K.ACC    a desk accessory, opened twice, single-tasking and MultiTOS
#   TIMER68K.PRG  waits last as long as they should while the mouse moves
#   RETROWP, GACS their original 68k builds (skipped without them), put to the
#                 native ports' checks (tests/ports.sh)
# With a program given, only that one runs, its files next to it on C:.
# For other GEM programs: tests/gem68.py.
# Run from the project root; make test-m68k builds everything first.
set -u
cpu=$1; shift
single=${1:-} SHOW=${SHOW:-}
HATARI_SRC=${HATARI_SRC:-none}
if [ "$cpu" = x32 ]; then ELF=build/pc64/tos.elf QEMU=qemu-system-x86_64 APPS=build/apps64
else ELF=build/pc/tos.elf QEMU=qemu-system-i386 APPS=build/apps; fi
OUT=build/test-m68k/$cpu
TIMEOUT=${TIMEOUT:-60}
mkdir -p "$OUT"
export MTOOLS_SKIP_CHECK=1
img=$OUT/disk.img log=$OUT/console.log
tests/mkdisk.sh "$img" "$APPS"
fails=0

{
	if [ $# -gt 0 ]; then
		mcopy -o -i "$img@@1048576" "$1" :: 2>/dev/null
		p=$(basename "$1" | tr a-z A-Z); shift
		echo "$p $*"
		echo 'echo status $?'
	else
		mcopy -o -i "$img@@1048576" build/m68k/test/T68K.TOS ::
		echo 'T68K.TOS one two'
		echo 'echo t68k status $?'
		mcopy -o -i "$img@@1048576" build/m68k/test/FPU68K.TOS ::
		echo 'FPU68K.TOS'
		if [ -f "$HATARI_SRC/tests/gemdos/gmdostst.tos" ]; then
			mcopy -o -i "$img@@1048576" "$HATARI_SRC/tests/cpu/int_test.tos" ::INT_TEST.TOS
			echo 'INT_TEST.TOS'
			echo 'echo int_test status $?'
			mcopy -o -i "$img@@1048576" "$HATARI_SRC/tests/gemdos/gmdostst.tos" ::GMDOSTST.TOS
			echo 'GMDOSTST.TOS'
			echo 'echo gmdostst status $?'
		fi
		echo 'HELLO after 68k'
	fi
	echo 'exit 7'
} > "$OUT/TEST.BAT"
[ -n "${EXTRA:-}" ] && mcopy -o -s -i "$img@@1048576" $EXTRA ::
mcopy -o -i "$img@@1048576" "$OUT/TEST.BAT" ::
: > "$log"
$QEMU -kernel $ELF -append "test tee" -m 64 -rtc base=localtime \
	-drive "file=$img,format=raw,if=ide,index=0" -display none -no-reboot \
	-debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x04 &
q=$! i=0
while [ $i -lt $((TIMEOUT * 5)) ]; do
	grep -aqE "B2: OK|B2: FAIL|FAIL .*SHELL|PANIC" "$log" && break
	kill -0 $q 2>/dev/null || break
	sleep 0.2; i=$((i + 1))
done
sleep 0.5
kill $q 2>/dev/null; wait $q 2>/dev/null
sed -n '/^C:.> /,$p' "$log" | tr -d '\r' > "$OUT/run.txt"
[ -n "$single$SHOW" ] && cat "$OUT/run.txt"

want() {   # <name> <line>
	if grep -aqF -- "$2" "$OUT/run.txt"; then echo "PASS $cpu-$1"
	else echo "FAIL $cpu-$1: no '$2'"; fails=$((fails + 1)); fi
}
if grep -q T68K.TOS "$OUT/TEST.BAT"; then
	grep -a "^FAIL " "$OUT/run.txt"
	want t68k "0 failed"
	want t68k-status "t68k status 0"
	if grep -aE '^[a-z0-9]+ -?[0-9]' "$OUT/run.txt" | sed -n '/^atan /,/^mul /p' | cmp -s - m68k/test/fpu68k.txt
	then echo "PASS $cpu-fpu"
	else echo "FAIL $cpu-fpu: not a 68882's results (diff run.txt m68k/test/fpu68k.txt)"; fails=$((fails + 1)); fi
	if grep -q GMDOSTST "$OUT/TEST.BAT"; then
		want gmdostst "gmdostst status 0"
		want int_test "int_test status 0"
		[ "$(grep -ac ": *OK" "$OUT/run.txt")" -ge 34 ] || { echo "FAIL $cpu-hatari-tests: OKs missing"; fails=$((fails + 1)); }
	fi
	want native-after "2 argument(s)"

	X32=0; [ "$cpu" = x32 ] && X32=1
	export X32
	gem() {    # <name> <program> <depth>
		local d=$OUT/$1 gi=build/test-m68k/gem/$cpu-$1.img r
		mkdir -p "$d"; cp "$2" "$d/"
		DEPTH=$3 python3 tests/gem68.py "$cpu-$1" "$d" "$(basename "$2")" > "$OUT/$1.txt" 2>&1
		r=$(mtype -i "$gi@@1048576" ::APP/GEM68K.OUT 2>/dev/null || mtype -i "$gi@@1048576" ::GEM68K.OUT 2>/dev/null)
		if echo "$r" | grep -q "GEM68K: 0 failed"; then echo "PASS $cpu-$1"
		else echo "FAIL $cpu-$1:"; echo "$r" | grep -v "^ok"; cat "$OUT/$1.txt"; fails=$((fails + 1)); fi
	}
	gem gem8 build/m68k/test/GEM68K.PRG 8
	gem gem32 build/m68k/test/GEM68K.PRG 32
	gem gem-native "build/m68k/$cpu/GEMX86.PRG" 8

	# stage 3: Line-A's pixels as on TOS 4.04, the hooks' counts, an accessory
	T=build/m68k/test
	stage3() { # <name> <directory> <program> <depth> <boot words> <seconds> [actions]
		local n=$1 d=$2 p=$3; export DEPTH=$4 BOOT=$5 WAIT=$6; shift 6
		python3 tests/gem68.py "$cpu-$n" "$d" "$p" "$@" > "$OUT/$n.txt" 2>&1
		img3=build/test-m68k/gem/$cpu-$n.img@@1048576
		unset DEPTH BOOT WAIT
	}
	mkdir -p "$OUT/line" "$OUT/hook" "$OUT/acc"
	cp $T/LINE68K.PRG "$OUT/line/"; cp $T/HOOK68K.PRG "$OUT/hook/"; cp $T/ACC68K.ACC "$OUT/acc/"
	: > "$OUT/hook/HOOK68K.MOU"
	for d in 8 32; do
		stage3 line$d "$OUT/line" LINE68K.PRG $d "" 6 wait:3
		if mtype -i "$img3" ::APP/LINE68K.OUT 2>/dev/null | tr -d '\r' | diff - m68k/test/line68k.txt > "$OUT/line$d.diff"
		then echo "PASS $cpu-line$d"
		else echo "FAIL $cpu-line$d: $OUT/line$d.diff"; fails=$((fails + 1)); fi
	done
	mkdir -p "$OUT/scr"; cp $T/SCR68K.PRG "$OUT/scr/"; printf 'SCR68K.PRG low\r\n' > "$OUT/scr/ST68K.INF"
	stage3 scr "$OUT/scr" SCR68K.PRG 8 "" 6 wait:3
	if mtype -i "$img3" ::APP/SCR68K.OUT 2>/dev/null | tr -d '\r' | diff - m68k/test/scr68k.txt > "$OUT/scr.diff"
	then echo "PASS $cpu-scr"
	else echo "FAIL $cpu-scr: $OUT/scr.diff"; fails=$((fails + 1)); fi
	# GEM on the high resolution screen; the results are TOS 1.04's
	mkdir -p "$OUT/hi"; cp $T/HI68K.PRG "$OUT/hi/"; printf 'HI68K.PRG high\r\n' > "$OUT/hi/ST68K.INF"
	for d in 8 32; do
		stage3 hi$d "$OUT/hi" HI68K.PRG $d "" 6 wait:6
		if mtype -i "$img3" ::APP/HI68K.OUT 2>/dev/null | tr -d '\r' | diff - m68k/test/hi68k.txt > "$OUT/hi$d.diff"
		then echo "PASS $cpu-hi$d"
		else echo "FAIL $cpu-hi$d: $OUT/hi$d.diff"; fails=$((fails + 1)); fi
	done
	mkdir -p "$OUT/spec"; cp $T/SPEC68K.PRG "$OUT/spec/"; printf 'SPEC68K.PRG low\r\n' > "$OUT/spec/ST68K.INF"
	stage3 spec "$OUT/spec" SPEC68K.PRG 32 "" 6 move:600,470 wait:2 shot:x
	if python3 tests/spec.py "build/test-m68k/gem/$cpu-spec-x.png" > "$OUT/spec.diff"
	then echo "PASS $cpu-spec"
	else echo "FAIL $cpu-spec: $(cat "$OUT/spec.diff")"; fails=$((fails + 1)); fi
	export LEAST=4
	stage3 hook "$OUT/hook" HOOK68K.PRG 8 "" 6 wait:4 move:200,200 click move:300,220 click wait:5
	unset LEAST
	r=$(mtype -i "$img3" ::APP/HOOK68K.OUT 2>/dev/null)
	if [ "$(echo "$r" | grep -c "^ok")" = 20 ] && ! echo "$r" | grep -q FAIL; then echo "PASS $cpu-hook"
	else echo "FAIL $cpu-hook:"; echo "$r" | grep -v "^ok"; cat "$OUT/hook.txt"; fails=$((fails + 1)); fi
	modes="'' mint"; grep -aq "no Atari in here" "$ELF" && modes="''"     # XGEM is always multitasking
	eval "set -- $modes"
	for m in "$@"; do            # MultiTOS has its System messages first in the menu
		y=60 w=6; [ -n "$m" ] && y=76 w=14
		stage3 acc$m "$OUT/acc" ACC68K.ACC 8 "$m" $w move:300,300 click wait:1 move:40,9 wait:1 move:70,$y click wait:3 \
			key:ret wait:2 move:40,9 wait:1 move:70,$y click wait:3 key:ret wait:2
		r=$(mtype -i "$img3" ::ACC68K.OUT 2>/dev/null | tr -d '\r' | tr '\n' '/')
		if [ "$r" = "loaded ok/open 1: ok/open 2: ok/" ]; then echo "PASS $cpu-acc$m"
		else echo "FAIL $cpu-acc$m: $r"; cat "$OUT/acc$m.txt"; fails=$((fails + 1)); fi
	done

	# a long wait behind a short one that the mouse cuts off (Atari's AES: over early)
	mkdir -p "$OUT/timer" "$OUT/timeracc"; cp $T/TIMER68K.PRG "$OUT/timer/"; cp $T/TIMERACC.ACC "$OUT/timeracc/"
	export ACC="$OUT/timeracc"
	stage3 timer "$OUT/timer" TIMER68K.PRG 8 "" 2 $(for i in $(seq 1 60); do echo "move:$((300 + i * 3)),$((300 + i % 2 * 9))"; done) wait:1
	unset ACC
	r=$(mtype -i "$img3" ::TIMER.OUT 2>/dev/null | tr -d '\r')
	if [ "$(echo "$r" | grep -c "^ok")" -ge 3 ] && ! echo "$r" | grep -q FAIL; then echo "PASS $cpu-timer"
	else echo "FAIL $cpu-timer:" $r; fails=$((fails + 1)); fi

	# a program that ends with the pointer on the menu bar, beside the titles and on one
	mkdir -p "$OUT/mbar"; cp $T/MBAR68K.PRG "$OUT/mbar/"
	export LEAST=3
	stage3 mbar "$OUT/mbar" MBAR68K.PRG 8 "" 2 move:500,8 shot:w wait:12 shot:x
	stage3 mbar2 "$OUT/mbar" MBAR68K.PRG 8 "" 2 move:30,8 wait:12 move:500,300 click wait:3 shot:x
	unset LEAST
	m=build/test-m68k/gem/$cpu-mbar
	if python3 tests/mbar.py $m-x.png ${m}2-x.png && ! python3 tests/mbar.py $m-w.png > /dev/null; then echo "PASS $cpu-mbar"
	else echo "FAIL $cpu-mbar"; fails=$((fails + 1)); fi

	# a program that crashes with its menu's memory gone and an hourglass up, and one that just ends with it: the
	# desktop is whole afterwards, with its arrow
	mkdir -p "$OUT/bomb" "$OUT/bombe"; cp $T/BOMB68K.PRG "$OUT/bomb/"; cp $T/BOMB68K.PRG "$OUT/bombe/"; echo x > "$OUT/bombe/BOMB68K.BEE"
	export LEAST=3
	stage3 bomb "$OUT/bomb" BOMB68K.PRG 8 "" 2 move:300,340 wait:3 shot:w key:ret wait:3 shot:x
	mtype -i "$img3" ::APP/BOMB68K.OUT > "$OUT/bomb.out" 2>/dev/null
	stage3 bombe "$OUT/bombe" BOMB68K.PRG 8 "" 2 move:300,340 wait:4 shot:x
	unset LEAST
	m=build/test-m68k/gem/$cpu-bomb
	if [ "$(cat "$OUT/bomb.out")" = menu ] && python3 tests/bomb.py $m-w.png $m-x.png ${m}e-x.png; then echo "PASS $cpu-bomb"
	else echo "FAIL $cpu-bomb"; fails=$((fails + 1)); fi

	# XGDOS: the same results native and 68000, on both CPUs, and the same PDF
	if [ -f "build/xgdos/$cpu/XGDOS.PRG" ]; then
		for t in 68k native mint; do
			gp=$T/GDOS68K.PRG b= w=6
			[ $t = native ] && gp=build/m68k/$cpu/GDOSX86.PRG
			[ $t = mint ] && b=mint w=14
			mkdir -p "$OUT/gdos-$t"; cp "$gp" "$OUT/gdos-$t/"
			export GDOS=1
			stage3 gdos-$t "$OUT/gdos-$t" "$(basename "$gp")" 8 "$b" $w wait:5
			unset GDOS
			{ mtype -i "$img3" ::APP/GDOS.OUT 2>/dev/null || mtype -i "$img3" ::GDOS.OUT 2>/dev/null; } | tr -d '\r' > "$OUT/gdos-$t.out"
			mtype -i "$img3" ::PRINTS/PRN0001.PDF > "$OUT/gdos-$t.pdf" 2>/dev/null
			if cmp -s "$OUT/gdos-$t.out" m68k/test/gdos68k.txt && [ -s "$OUT/gdos-$t.pdf" ] &&
			   cmp -s "$OUT/gdos-$t.pdf" "$OUT/gdos-68k.pdf"; then echo "PASS $cpu-gdos-$t"
			else echo "FAIL $cpu-gdos-$t: diff $OUT/gdos-$t.out m68k/test/gdos68k.txt"; fails=$((fails + 1)); fi
		done
		# XGDOSHI: the same numbers, and smoothed letters in the right colours
		mkdir -p "$OUT/gdos-smooth"; cp "$T/GDOS68K.PRG" "$OUT/gdos-smooth/"
		export GDOS=1 SMOOTH=1
		stage3 gdos-smooth "$OUT/gdos-smooth" GDOS68K.PRG 32 "" 6 wait:5 shot:s
		unset GDOS SMOOTH
		mtype -i "$img3" ::APP/GDOS.OUT 2>/dev/null | tr -d '\r' | grep -v "^screen text" > "$OUT/gdos-smooth.out"
		if grep -v "^screen text" m68k/test/gdos68k.txt | cmp -s - "$OUT/gdos-smooth.out" &&
		   python3 tests/smooth.py "${img3%%.img*}-s.png"; then echo "PASS $cpu-gdos-smooth"
		else echo "FAIL $cpu-gdos-smooth"; fails=$((fails + 1)); fi
	fi

	RWP=${RETROWP:-none}/bin/atari
	GACS68=${GACS:-none}/build/gem/GACS.PRG
	if [ -f "$RWP/RETROWP.PRG" ] && [ -f "$RWP/LAUNCH.PRG" ] && [ -f "$GACS68" ]; then
		mkdir -p "$OUT/ports"
		cp "$RWP/RETROWP.PRG" "$RWP/LAUNCH.PRG" "$GACS68" "$OUT/ports/"
		PORTS=$OUT/ports OUT=$OUT/ports-out tests/ports.sh "$cpu" 2>/dev/null | sed "s/ $cpu-/ $cpu-68k-/" | tee "$OUT/ports.txt"
		grep -q "^FAIL" "$OUT/ports.txt" && fails=$((fails + 1))
	else
		echo "SKIP $cpu-68k-ports: no 68k builds of RetroWP and GACS"
	fi
fi
exit $((fails > 0))
