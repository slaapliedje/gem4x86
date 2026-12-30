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
		grep -q "cut.*WRONG" $B.log && bad="$bad a file cut wrongly"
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
# long names: tests/gemdos/long.c keeps its own book; then fsck.fat, and mtools has to see the same names
i386-tos-gcc -O1 -w -o $D/long.prg tests/gemdos/long.c > /dev/null || exit 1
for seed in ${LONGSEEDS:-1 2}; do
	mkdir -p $D/long; cp $D/long.prg $D/long/LONG.PRG; echo "$seed ${LONGCALLS:-800} EFG" > $D/long/OPS.CFG; B=$D/long-$seed
	truncate -s 0 $B.img; truncate -s 150M $B.img
	printf 'label: dos\nstart=2048, size=16384, type=1\nstart=18432, size=81920, type=6\nstart=100352, size=204800, type=c\n' | sfdisk -q $B.img || exit 1
	mkfs.fat -F 12 -s 8 --offset ${S[0]} $B.img $((N[0] / 2)) > /dev/null 2>&1 || exit 1
	mkfs.fat -F 16 -s 4 --offset ${S[1]} $B.img $((N[1] / 2)) > /dev/null 2>&1 || exit 1
	mkfs.fat -F 32 -s 1 --offset ${S[2]} $B.img $((N[2] / 2)) > /dev/null 2>&1 || exit 1
	KERNEL=$1 DISK2=$B.img timeout 300 python3 tests/gem68.py long $D/long LONG.PRG "until:LONG END" > $B.txt 2>&1
	mtype -i build/test-m68k/gem/long.img@@1048576 ::APP/LONG.LOG 2> /dev/null | tr -d '\r' > $B.log
	bad=
	[ "$(tail -1 $B.log)" = "END 0" ] || bad="$(grep -m3 ^FAIL $B.log | tr '\n' ' ') $B.log"
	i=0
	for d in E F G; do
		dd if=$B.img of=$B.part bs=1M iflag=skip_bytes,count_bytes skip=$((S[i] * 512)) count=$((N[i] * 512)) conv=sparse status=none
		if ! fsck.fat -n $B.part > $B-$i.fsck 2>&1 && grep -v "^fsck.fat\|clusters$\|Free cluster summary uninitialized\|^$" $B-$i.fsck > $B-$i.bad; then
			bad="$bad fsck $B-$i.bad"
		fi
		mdir -b -a -i $B.part "::Long Names" 2> /dev/null | sed 's#/$##; s#.*/##' | LC_ALL=C sort > $B-$i.their
		sed -n "s/^$d //p" $B.log | LC_ALL=C sort | cmp -s - $B-$i.their || bad="$bad other names in $B-$i.their"
		i=$((i + 1))
	done
	rm -f $B.part
	if [ -z "$bad" ]; then echo "PASS gemdos long names, seed $seed"; else echo "FAIL gemdos long names, seed $seed: $bad"; fails=$((fails + 1)); fi
done
exit $((fails > 0))
