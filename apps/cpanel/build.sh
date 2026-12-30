#!/bin/bash
# The control panel: gem4xe's (GPL-2, $GEM4XE), unchanged, with what its AES does for it (host.c)
cd "$(dirname "$0")/../.." || exit 1
export PATH=${TOSX86_SDK:=$PWD/../tosx86-sdk}/bin:$PATH; G=third_party/gem4xe; O=build/cpanel; mkdir -p $O
python3 $G/tools/cpanelrsc.py $O/CPANEL.RSC $O/cpanelrsc.h > /dev/null || exit 1
mkdir -p $O/src; cp $G/src/app/cpx.h $O/src/; cp $G/src/apps/cpanel.c $G/src/apps/cpanelacc.c $O/src/       # (away from gem4xe's own gem.h)
i386-tos-gcc -O2 -std=gnu99 -Wall -Wno-pointer-sign -Wno-unused-function -Iapps/cpanel/compat -I$O -I$O/src -o $O/CPANEL.ACC \
	$O/src/cpanel.c $O/src/cpanelacc.c apps/cpanel/host.c -lgem

# the modules: gem4xe's header maker, our start and the program behind it
S=$TOSX86_SDK; mkdir -p $O/CPX
module() {      # NAME SOURCE HEADER
	i386-tos-gcc -O2 -std=gnu99 -Wall -Wno-pointer-sign -Wno-unused-function -Iapps/cpanel/compat -I$O -I$O/src -c -o $O/start.o apps/cpanel/modules/start.c &&
	i386-tos-gcc -O2 -std=gnu99 -Wall -Wno-pointer-sign -Wno-unused-function -Iapps/cpanel/compat -I$O -I$O/src -c -o $O/$1.o $2 &&
	ld.lld -m elf_i386 -T $S/lib/prg.ld --emit-relocs -nostdlib -o $O/$1.elf $O/start.o $O/$1.o $S/build/i386/libgem.a $S/build/i386/libc.a &&
	$S/bin/elf2prg $O/$1.elf $O/$1.prg && python3 - $G/tools $3 $O/$1.prg $O/CPX/$1.CPX <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import mkcpx
spec = mkcpx.parse(open(sys.argv[2]).read(), sys.argv[2])
open(sys.argv[4], "wb").write(bytes(mkcpx.header(spec)) + open(sys.argv[3], "rb").read())
PY
}
module SOUND apps/cpanel/modules/sound.c apps/cpanel/modules/sound.cpxh
module NETWORK apps/cpanel/modules/network.c apps/cpanel/modules/network.cpxh
module KEYBOARD apps/cpanel/modules/keyboard.c apps/cpanel/modules/keyboard.cpxh
module JOYSTICK apps/cpanel/modules/joystick.c apps/cpanel/modules/joystick.cpxh
