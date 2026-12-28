#!/bin/bash
# tests/floppy.sh <i386|x32>: disks of five formats in A:, one after the other in the running system (as
# with a Gotek): read, written, through GEMDOS and the XBIOS, one write protected (its alert is
# answered with Cancel), and tracks formatted.
# Afterwards mtools compares the copies and fsck.fat checks the disks. make test-floppy.
set -u
cpu=$1 D=build/test-floppy/$1
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk}
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
[ -d "$SDK/build" ] || { echo "SKIP floppy: no SDK"; exit 0; }
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
mkdir -p "$D/prg"
"$cpu"-tos-gcc -O2 -w -o "$D/prg/FLOP.PRG" tests/floppy/flop.c > /dev/null || exit 1
python3 -c "open('$D/pat.bin','wb').write(bytes((r*7+(r>>9))&255 for r in range(150001)))"
disk() { # name, KB, mkfs options
	truncate -s 0 "$D/$1.img"; truncate -s "$2"K "$D/$1.img"
	mkfs.fat -F 12 "${@:3}" "$D/$1.img" > /dev/null 2>&1 || exit 1
	printf '%-8s' "$1" > "$D/id.txt"
	mcopy -i "$D/$1.img" "$D/pat.bin" ::PATTERN.BIN
	mcopy -i "$D/$1.img" "$D/id.txt" ::ID.TXT
}
disk pc1440 1440 -g 2/18
disk pc720 720 -g 2/9 -s 2
disk st800 800 -g 2/10 -s 2 -r 112
disk prot 1440 -g 2/18
disk fmt720 720 -g 2/9 -s 2
echo x > "$D/x"; mcopy -i "$D/fmt720.img" "$D/x" ::FORMAT.ME
[ "$cpu" = x32 ] && export X32=1
P=$PWD/$D
FLOPPY=$P/pc1440.img BOOT=${BOOT:-} timeout 280 python3 tests/gem68.py floppy-$cpu "$D/prg" FLOP.PRG wait:14 floppy:$P/pc720.img wait:22 \
	floppy:$P/st800.img wait:22 floppy:$P/prot.img:ro wait:10 move:363,281 click wait:4 click wait:4 click wait:4 floppy:$P/fmt720.img wait:45 > "$D/run.txt" 2>&1
mtype -i build/test-m68k/gem/floppy-$cpu.img@@1048576 ::FLOP.LOG 2>/dev/null | tr -d '\r' > "$D/flop.log"
fails=0
# (QEMU fills with 0 whatever it is asked to)
result() { if [ "$2" = 0 ]; then echo "PASS $cpu-floppy $1"; else echo "FAIL $cpu-floppy $1: $D/flop.log"; fails=$((fails + 1)); fi; }
for d in pc1440 pc720 st800; do
	grep -q "^$d *: read ok, write ok, back ok, boot sector ok, last track 0" "$D/flop.log" &&
		mcopy -n -o -i "$D/$d.img" ::COPY.BIN "$D/back.bin" 2>/dev/null && cmp -s "$D/back.bin" "$D/pat.bin" &&
		fsck.fat -n "$D/$d.img" > "$D/$d.fsck" 2>&1
	result $d $?
done
grep -q "^prot *: read ok, write protected, boot sector ok" "$D/flop.log"; result "write protected" $?
grep -q "^format: 0 bad, reads 0 \(e5\|00\)" "$D/flop.log"; result format $?
exit $((fails > 0))
