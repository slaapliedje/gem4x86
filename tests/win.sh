#!/bin/bash
# tests/win.sh: Windows programs on the runner (win/). Needs mingw, and a MSVCRT.DLL of the 1990s (it came with many
# programs; it is Microsoft's and not in here): MSVCRT=its path.
cd "$(dirname "$0")/.." || exit 1
command -v i686-w64-mingw32-gcc > /dev/null || { echo "SKIP win: no mingw"; exit 0; }
[ -f "${MSVCRT:-}" ] || { echo "SKIP win: no MSVCRT.DLL (MSVCRT=...)"; exit 0; }
D=build/test-win; mkdir -p $D/con
i686-w64-mingw32-gcc -O1 -D__MSVCRT_VERSION__=0x0600 -U_UCRT -D__USE_MINGW_ANSI_STDIO=0 -fno-builtin -nostdlib -nostartfiles -e _mainCRTStartup \
	-o $D/con/CONTEST.EXE win/test/con.c -lmsvcrt-os -lwinmm -lgdi32 -lkernel32 -lgcc 2> $D/cc.txt || { echo "FAIL win: $D/cc.txt"; exit 1; }
cp "$MSVCRT" $D/con/MSVCRT.DLL
WAV=$PWD/$D/win.wav timeout 100 python3 tests/dos.py wincon $D/con "type:contest one two" "until:CONTEST:" > /dev/null 2>&1
tr -d '\r' < build/test-dos/wincon.log | sed -n 's/^\(PASS\|FAIL\) /\1 win-con /p'
grep -aq '^CONTEST: 0 failed' build/test-dos/wincon.log
