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
[ "$(part 2 | grep -c '^LONG.*~')" = 40 ] && [ "$(part 2 | awk '/^LONG/{print $1}' | sort -u | wc -l)" = 40 ]; result "their names differ" $?
part 3 | grep ' ok$' | sort | cmp -s - <(sort $D/one.want); result "the first one again" $?
[ "$(grep -c '^start 42$' $D/$cpu.log)" = 3 ]; result "a program started from it" $?
[ "$(grep -c '^create -13$' $D/$cpu.log)" = 3 ] && [ "$(grep -c '^free 0 of' $D/$cpu.log)" = 3 ]; result "write protected" $?
exit $((fails > 0))
