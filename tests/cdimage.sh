#!/bin/bash
# tests/cdimage.sh <i386|x32>: images in the CD drive (X_CDIMAGE): the discs of tests/cd.sh as files on C:, one
# raw (2352 bytes a block) and in many pieces. i386 without a CD drive, x32 with one and a disc. make test-cdimage.
set -u
cpu=$1 D=build/test-cd
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk}
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
[ -d "$SDK/build" ] || { echo "SKIP cdimage: no SDK"; exit 0; }
command -v genisoimage > /dev/null || { echo "SKIP cdimage: no genisoimage"; exit 0; }
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
rm -rf $D/i-$cpu; mkdir -p $D/i-$cpu $D/root/I/DEEP
[ $D/two.iso -nt tests/cd/mkcd.py ] || python3 tests/cd/mkcd.py $D || exit 1
"$cpu"-tos-gcc -O2 -w -DIMAGES -o $D/i-$cpu/CDTEST.PRG tests/cd/cdtest.c > /dev/null || exit 1
python3 - $D <<'PY'
import os, random, sys
D = sys.argv[1]
b = open(D + "/one.iso", "rb").read()
raw = b"".join(b"\0" + b"\xff" * 10 + b"\0" + bytes([0, 2, i % 75, 1]) + b[2048 * i:2048 * i + 2048] + bytes(288) for i in range(len(b) // 2048))
open(D + "/root/I/DEEP/ONE.BIN", "wb").write(raw)
open(D + "/root/I/NOISE.BIN", "wb").write(random.Random(1).randbytes(200000))
PY
cp $D/two.iso $D/root/I/TWO.ISO
P=$PWD/$D
third="the first one again"
export CD="no drive"
[ "$cpu" = x32 ] && export X32=1 CD=$P/one.iso && third="taken out: the drive's own disc"
HOLES=60 ACC=$D/root BOOT=nofloppy timeout 200 python3 tests/gem68.py cdi-$cpu $D/i-$cpu CDTEST.PRG wait:45 > $D/i-$cpu.txt 2>&1
mtype -i build/test-m68k/gem/cdi-$cpu.img@@1048576 ::CD.LOG 2>/dev/null | tr -d '\r' > $D/i-$cpu.log
fails=0
result() { if [ "$2" = 0 ]; then echo "PASS $cpu-cdimage $1"; else echo "FAIL $cpu-cdimage $1: $D/i-$cpu.log"; fails=$((fails + 1)); fi; }
part() { awk -v n="$1" '/^DISC/{k++} k==n&&/^DISC|^END/{next} k==n' $D/i-$cpu.log; }
part 1 | grep ' ok$' | sort | cmp -s - <(sort $D/one.want); result "every file of a raw image" $?
grep -q "ONE.BIN, .* [1-9][0-9] pieces" build/test-m68k/gem/cdi-$cpu.log; result "it was in many pieces" $?
part 2 | grep ' ok$' | awk '{print $2, $3}' | sort | cmp -s - <(awk '{print $(NF-2), $(NF-1)}' $D/two.want | sort); result "another image" $?
part 3 | grep ' ok$' | sort | cmp -s - <(sort $D/one.want); result "$third" $?
[ "$(grep -c '^start 42$' $D/i-$cpu.log)" = 3 ] && [ "$(grep -c '^create -13$' $D/i-$cpu.log)" = 3 ]; result "programs start, nothing is written" $?
grep -q '^missing -33$' $D/i-$cpu.log && grep -q '^no image -2$' $D/i-$cpu.log; result "what is no image is refused" $?
exit $((fails > 0))
