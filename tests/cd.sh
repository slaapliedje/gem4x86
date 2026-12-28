#!/bin/bash
# tests/cd.sh <i386|x32>: two discs in a CD drive, changed while the system runs: CDTEST.PRG reads every file
# through GEMDOS, starts a program from the disc, tries to write there. make test-cd.
set -u
cpu=$1 D=build/test-cd
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk}
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
[ -d "$SDK/build" ] || { echo "SKIP cd: no SDK"; exit 0; }
command -v genisoimage > /dev/null || { echo "SKIP cd: no genisoimage"; exit 0; }
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
mkdir -p $D/$cpu
[ $D/two.iso -nt tests/cd/mkcd.py ] || python3 tests/cd/mkcd.py $D || exit 1
"$cpu"-tos-gcc -O2 -w -o $D/$cpu/CDTEST.PRG tests/cd/cdtest.c > /dev/null || exit 1
[ "$cpu" = x32 ] && export X32=1
P=$PWD/$D
CD=$P/one.iso BOOT=nofloppy timeout 200 python3 tests/gem68.py cd-$cpu $D/$cpu CDTEST.PRG wait:20 cd:$P/two.iso wait:20 cd:none wait:5 \
	cd:$P/one.iso wait:20 > /dev/null 2>&1
mtype -i build/test-m68k/gem/cd-$cpu.img@@1048576 ::CD.LOG 2>/dev/null | tr -d '\r' > $D/$cpu.log
fails=0
result() { if [ "$2" = 0 ]; then echo "PASS $cpu-cd $1"; else echo "FAIL $cpu-cd $1: $D/$cpu.log"; fails=$((fails + 1)); fi; }
part() { awk -v n="$1" '/^DISC/{k++} k==n&&/^DISC|^END/{next} k==n' $D/$cpu.log; }        # the n-th disc's lines
part 1 | grep ' ok$' | sort | cmp -s - <(sort $D/one.want); result "every file of the first disc" $?
# the second one's names are too long, and cut
part 2 | grep ' ok$' | awk '{print $2, $3}' | sort | cmp -s - <(awk '{print $(NF-2), $(NF-1)}' $D/two.want | sort); result "a disc with long names" $?
[ "$(part 2 | grep -c '^LONG.*~')" = 40 ] && [ "$(part 2 | awk '/^LONG.*ok$/{print $1}' | sort -u | wc -l)" = 40 ]; result "their names differ" $?
part 3 | grep ' ok$' | sort | cmp -s - <(sort $D/one.want); result "the first one again" $?
part 2 | sed -n 's/ long$//p' | sort | cmp -s - <(sed 's/ [0-9a-f]* ok$//' $D/two.want | sort); result "its long names" $?
[ "$(grep -c '^start 42$' $D/$cpu.log)" = 3 ]; result "a program started from it" $?
[ "$(grep -c '^create -13$' $D/$cpu.log)" = 3 ] && [ "$(grep -c '^free 0 of' $D/$cpu.log)" = 3 ]; result "write protected" $?
# folders side by side, met in the wrong order: CDDIRS.PRG looks into F, E, D, C, B, A and then into the folder in each
rm -rf $D/dirs; for pad in 0 1; do for l in A B C D E F; do for s in 1 2; do mkdir -p $D/dirs/$pad/$l/SUB$s; echo "$l$s" > $D/dirs/$pad/$l/SUB$s/FILE.TXT; done; done; done
mkdir -p $D/dirs/1/A0 $D/dirs$cpu
"$cpu"-tos-gcc -O2 -w -o $D/dirs$cpu/CDDIRS.PRG tests/cd/cddirs.c > /dev/null || exit 1
for pad in 0 1; do
	genisoimage -quiet -J -r -o $D/dirs$pad.iso $D/dirs/$pad
	CD=$P/dirs$pad.iso BOOT=nofloppy timeout 100 python3 tests/gem68.py cdd-$cpu $D/dirs$cpu CDDIRS.PRG wait:5 > /dev/null 2>&1
	[ "$(mtype -i build/test-m68k/gem/cdd-$cpu.img@@1048576 ::CDD.LOG 2>/dev/null | tr -d '\r')" = "24 of 24" ]; result "folders side by side ($pad)" $?
done
exit $((fails > 0))
