#!/bin/sh
# Build the B1d test disk: 64 MB, MBR with two partitions.
#   1: FAT16 (type 06), 32 MB at sector 2048, 2 KB clusters  -> C:
#   2: FAT12 (type 01), 16 MB after it,      8 KB clusters  -> D:
# C: holds HELLO.TXT (known text) and SCRATCH.BIN (4 KB of zeros the test overwrites),
# for B2 HELLO.PRG, SHELL.PRG and TEST.BAT, for B3 VDRAW.PRG and VMOUSE.PRG, for B4 GTEST.PRG and ACCTEST.ACC, for B5 SPAWN.PRG, SIGTEST.PRG, UFSTEST.PRG and MTTEST.PRG, MEMTEST.PRG, for B6 LIBCTEST.PRG. Run from the project root.
# A second argument picks the programs' directory (build/apps64 for pc64).
set -eu
img=$1 apps=${2:-build/apps}
rm -f "$img"
truncate -s 64M "$img"
printf 'label: dos\n2048,65536,06\n67584,32768,01\n' | sfdisk -q "$img"
mkfs.fat -F 16 -s 4 -n TOSX_C --offset=2048 "$img" 32768 >/dev/null 2>&1
mkfs.fat -F 12 -s 16 -n TOSX_D --offset=67584 "$img" 16384 >/dev/null 2>&1
tmp=$(mktemp -d)
printf 'Hello from TOS/x86 B1d\n' > "$tmp/HELLO.TXT"
head -c 4096 /dev/zero > "$tmp/SCRATCH.BIN"
printf 'drive D\n' > "$tmp/DRIVED.TXT"
# PLAIN=1: without the files that make the kernel take it for its test disk (and write on it)
[ -n "${PLAIN:-}" ] || MTOOLS_SKIP_CHECK=1 mcopy -i "$img@@1048576" "$tmp/HELLO.TXT" "$tmp/SCRATCH.BIN" ::
# B2: the x86 programs and the shell script (make apps builds them)
for f in $apps/HELLO.PRG $apps/SHELL.PRG $apps/VDRAW.PRG $apps/VMOUSE.PRG $apps/GTEST.PRG $apps/ACCTEST.ACC $apps/SPAWN.PRG $apps/SIGTEST.PRG $apps/UFSTEST.PRG $apps/MTTEST.PRG $apps/MEMTEST.PRG $apps/LIBCTEST.PRG tests/TEST.BAT; do
	[ "${PLAIN:-}$f" = 1tests/TEST.BAT ] && continue
	[ -f "$f" ] && MTOOLS_SKIP_CHECK=1 mcopy -i "$img@@1048576" "$f" ::
done
# the desktop: XGEM (32-bit only so far)
X=${XGEM:-$PWD/third_party/xgem}/dist/PC/XGEM
if [ "$apps" = build/apps ] && [ -f "$X/XGEM.PRG" ]; then
	printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' > "$tmp/XGEM.CNF"
	MTOOLS_SKIP_CHECK=1 mmd -i "$img@@1048576" ::XGEM
	MTOOLS_SKIP_CHECK=1 mcopy -i "$img@@1048576" "$X"/*.PRG "$X"/*.APP "$tmp/XGEM.CNF" ::XGEM
fi
MTOOLS_SKIP_CHECK=1 mcopy -i "$img@@34603008" "$tmp/DRIVED.TXT" ::
rm -rf "$tmp"
