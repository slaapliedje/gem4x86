#!/bin/bash
# tests/gemdos.sh [KERNEL...]: tests/gemdos/ops.c, random GEMDOS calls, on FAT12, FAT16 and FAT32 disks, with several seeds. Then
# fsck.fat, and with more than one kernel their answers are compared. SEEDS, CALLS. make test-gemdos.
set -u
cd "$(dirname "$0")/.."
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk} D=build/test-gemdos
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
[ -d "$SDK/build" ] || { echo "SKIP gemdos: no SDK"; exit 0; }
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
mkdir -p $D/prg
i386-tos-gcc -O2 -w -o $D/prg/OPS.PRG tests/gemdos/ops.c -lgem > /dev/null || exit 1
[ $# = 0 ] && set -- build/pc/tos.elf
fails=0
S=(2048 18432 100352) N=(16384 81920 204800)             # 8 MB FAT12, 40 MB FAT16, 100 MB FAT32
for seed in ${SEEDS:-1 2 3}; do
	echo "$seed ${CALLS:-4000} EFG $(($# > 1))" > $D/prg/OPS.CFG
	k=0
	for kernel in "$@"; do
		k=$((k + 1)); B=$D/$seed-$k
		truncate -s 0 $B.img; truncate -s 150M $B.img
		printf 'label: dos\nstart=2048, size=16384, type=1\nstart=18432, size=81920, type=6\nstart=100352, size=204800, type=c\n' | sfdisk -q $B.img || exit 1
		mkfs.fat -F 12 -s 8 --offset ${S[0]} $B.img $((N[0] / 2)) > /dev/null 2>&1 || exit 1
		mkfs.fat -F 16 -s 4 --offset ${S[1]} $B.img $((N[1] / 2)) > /dev/null 2>&1 || exit 1
		mkfs.fat -F 32 -s 1 --offset ${S[2]} $B.img $((N[2] / 2)) > /dev/null 2>&1 || exit 1
		KERNEL=$kernel DISK2=$B.img timeout 700 python3 tests/gem68.py ops-$k $D/prg OPS.PRG "until:OPS END" > $B.txt 2>&1
		mtype -i build/test-m68k/gem/ops-$k.img@@1048576 ::APP/OPS.LOG 2> /dev/null | tr -d '\r' > $B.log
		bad=
		[ "$(tail -1 $B.log)" = END ] || bad="stopped early"
		for i in 0 1 2; do
			dd if=$B.img of=$B.part bs=1M iflag=skip_bytes,count_bytes skip=$((S[i] * 512)) count=$((N[i] * 512)) conv=sparse status=none
			if ! fsck.fat -n $B.part > $B-$i.fsck 2>&1 && grep -v "^fsck.fat\|clusters$\|Free cluster summary uninitialized\|^$" $B-$i.fsck > $B-$i.bad; then
				bad="$bad fsck $B-$i.bad"
			fi
		done
		rm -f $B.part
		if [ -z "$bad" ]; then echo "PASS gemdos seed $seed, kernel $k: $(wc -l < $B.log) calls, disks clean"; else echo "FAIL gemdos seed $seed, kernel $k: $bad"; fails=$((fails + 1)); fi
	done
	[ $k = 2 ] && echo "     different answers: $(diff $D/$seed-1.log $D/$seed-2.log | grep -c '^<')"
done
exit $((fails > 0))
