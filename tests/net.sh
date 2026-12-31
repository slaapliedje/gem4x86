#!/bin/bash
# tests/net.sh <i386|x32>: programs' own connections: tests/net/nettest.c with the C library's
# sockets, against tests/net/server.py on this computer, through QEMU's network. make test-net.
set -u
cpu=$1 D=build/test-net/$1
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk}
export MTOOLS_SKIP_CHECK=1 PATH=$SDK/bin:$PATH
[ -d "$SDK/build" ] || { echo "SKIP net: no SDK"; exit 0; }
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
mkdir -p "$D/prg"
"$cpu"-tos-gcc -O2 -w -o "$D/prg/NETTEST.PRG" tests/net/nettest.c || exit 1
port=$((20000 + $$ % 20000))
python3 tests/net/server.py $port > "$D/server.txt" 2>&1 &
server=$!
echo "$port ${NAME:-}" > "$D/prg/NET.CFG"
trap 'kill $server 2>/dev/null' EXIT
if [ "$cpu" = x32 ]; then
	timeout 200 python3 tests/net/shell64.py $port "${NET:-e1000}" > "$D/run.txt" 2>&1; sed -i 's/\r$//' "$D/net.log"
else
	NET=${NET:-e1000} BOOT="net ${BOOT:-}" timeout 200 python3 tests/gem68.py net-$cpu "$D/prg" NETTEST.PRG wait:${SECS:-40} shot:a > "$D/run.txt" 2>&1
	mtype -i build/test-m68k/gem/net-$cpu.img@@1048576 ::NET.LOG 2>/dev/null | tr -d '\r' > "$D/net.log"
fi
sed -n "s/^\(PASS\|FAIL\) /\1 $cpu-net /p" "$D/net.log"
grep -q '^END' "$D/net.log" || { echo "FAIL $cpu-net: stopped early, $D/net.log"; exit 1; }
! grep -q '^FAIL' "$D/net.log"
