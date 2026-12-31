#!/bin/bash
# mkimage.sh FILE: a disk image with gem4x86 and its programs that starts on a PC with a BIOS. FB=1024x768x16 for another mode.
set -e
cd "$(dirname "$0")/.."
img=$1 fs=$1@@1048576
export MTOOLS_SKIP_CHECK=1 XGEM=$PWD/third_party/xgem
tests/mkdisk.sh "$img" build/apps
for f in HELLO.TXT SCRATCH.BIN TEST.BAT HELLO.PRG VMOUSE.PRG GTEST.PRG ACCTEST.ACC SPAWN.PRG SIGTEST.PRG UFSTEST.PRG MTTEST.PRG MEMTEST.PRG LIBCTEST.PRG; do
	mdel -i "$fs" "::$f" 2> /dev/null || true      # the tests' own
done
printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' 'run=1,C:\CPANEL.ACC' > build/XGEM.CNF
mcopy -o -i "$fs" build/XGEM.CNF ::XGEM
mcopy -s -o -i "$fs" build/cpanel/CPANEL.ACC build/cpanel/CPANEL.RSC build/cpanel/CPX ::
mmd -i "$fs" ::TOOLS
mcopy -o -i "$fs" build/cdimage/CDIMAGE.PRG build/gotek/GOTEK.APP ::TOOLS
# the games launcher, if Manx is there, whose network code it needs, and a list of certificates (CA=FILE)
MANX=${MANX:-$PWD/../manx-tosx86} CA=${CA:-/etc/ssl/certs/ca-certificates.crt}
if [ -f "$MANX/build/tosx86/libbearssl.a" ] && [ -f "$CA" ]; then
	make -s games MANX="$MANX"
	mmd -i "$fs" ::GAMES
	mcopy -o -i "$fs" build/games/GAMES.APP apps/games/TRIED.TXT ::GAMES
	mcopy -o -i "$fs" "$CA" ::GAMES/ROOTS.PEM
else
	echo "mkimage: without the games launcher (no $MANX/build/tosx86/libbearssl.a, or no $CA)"
fi
mcopy -o -i "$fs" COPYING ::COPYING.TXT
sed 's/$/\r/' LICENSES.md > build/LICENSES.TXT
mcopy -o -i "$fs" build/LICENSES.TXT ::
python3 tools/mkboot.py "$img" build/pc/tos.elf "gem net report fb=${FB:-800x600x16}"
