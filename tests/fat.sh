#!/bin/bash
# tests/fat.sh <i386|x32> [sata|pio]: on IDE disks with DMA, on SATA ones, or without DMA. FATTEST.PRG (68000) on a second disk with a FAT16 and a FAT32
# partition of 100 MiB each: a 48 MB file, 800 small ones, directories moved, a root that has to
# grow. Then fsck.fat on both. Run from the project root; make test-fat.
set -u
cpu=$1
bus=${2:-}
D=build/test-fat
[ "$bus" = sata ] && export MACHINE=q35
[ "$bus" = pio ] && export BOOT=nodma
name=$cpu${bus:+-$bus}
B=$D/$name.img
mkdir -p $D/prg
export MTOOLS_SKIP_CHECK=1
fails=0
${M68K_CC:-m68k-atari-mint-gcc} -O2 -s -w -o $D/prg/FATTEST.PRG "tests/fat/fattest.c" || exit 1

truncate -s 0 $B
truncate -s 204M $B
printf 'label: dos\nstart=2048, size=100MiB, type=6\nsize=100MiB, type=c\n' | sfdisk -q $B || exit 1
N=$((100 * 2048)) S1=2048 S2=$((2048 + N))
mkfs.fat -F 16 -S 512 --offset $S1 $B $((N / 2)) > /dev/null 2>&1 || exit 1
mkfs.fat -F 32 -s 1 -S 512 --offset $S2 $B $((N / 2)) > /dev/null 2>&1 || exit 1

[ "$cpu" = x32 ] && export X32=1
DISK2=$B python3 tests/gem68.py fat-$name $D/prg FATTEST.PRG "until:FAT END" > $D/$name.txt 2>&1
mtype -i build/test-m68k/gem/fat-$name.img@@1048576 ::FATTEST.LOG 2>/dev/null | tr -d '\r' > $D/$name.log

check() { # <drive> <name> <first sector>
	local n ok=1
	# 18 lines a drive, none of them a failure (D: is the test disk's 16 MB one: too small for the file)
	n=$(grep -c "^FAT $1 " $D/$name.log)
	[ "$n" -ge 15 ] && ! grep -q "^FAT $1 .*FAIL" $D/$name.log && grep -q "^FAT END" $D/$name.log || ok=0
	dd if=$B of=$D/$name.part bs=1M iflag=skip_bytes,count_bytes skip=$(($3 * 512)) count=$((N * 512)) conv=sparse status=none
	fsck.fat -n $D/$name.part > $D/$name-$2.fsck 2>&1 || {
		# FAT32: the count in FSInfo is left "unknown" on purpose (fsiold, fscl.c)
		grep -v "^fsck.fat\|clusters$\|Free cluster summary uninitialized\|^$" $D/$name-$2.fsck > $D/$name-$2.bad && ok=0; }
	if [ $ok = 1 ]; then echo "PASS $name-$2"; else echo "FAIL $name-$2: $D/$name.log, $D/$name-$2.fsck"; fails=$((fails + 1)); fi
}
check E fat16 $S1
check F fat32 $S2
[ $fails = 0 ]
