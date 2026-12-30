#!/bin/bash
# tests/ipx.sh: games over the network. The sealing and the talk with the router on this PC; then the launcher on an
# emulated one: it opens the port and shows an invitation, and it joins a game with one (tests/ipx/peer.py, which also
# attacks it). With DOSBox here, both ways with it too. Needs Open Watcom for dos/test/ipxt.c. make test-ipx.
set -u
cd "$(dirname "$0")/.."
XGEM=${XGEM:-$PWD/third_party/xgem} D=build/test-ipx P=tests/ipx/peer.py W=${WATCOM:-/opt/watcom}
export MTOOLS_SKIP_CHECK=1
fails=0
say() { if [ "$1" = 0 ]; then echo "PASS ipx $2"; else echo "FAIL ipx $2"; fails=$((fails + 1)); fi; }
mkdir -p $D/root/XGEM $D/root/GAMES $D/root/GOG/TEST $D/none $D/box
gcc -w -g -fsanitize=address,undefined -o $D/seal tests/ipx/seal.c dos/seal.c && python3 tests/ipx/seal.py $D/seal || fails=1
gcc -w -g -fsanitize=address,undefined -o $D/router tests/ipx/router.c apps/games/router.c && python3 tests/ipx/router.py $D/router || fails=1
[ -x $W/binl64/wcl ] && [ -f "$XGEM/dist/PC/XGEM/XGEM.PRG" ] || { echo "SKIP ipx games: no Open Watcom or XGEM"; exit $((fails > 0)); }
make -s games > $D/build.txt 2>&1 || { echo "FAIL ipx: it does not build"; exit 1; }
cp dos/test/ipxt.c $D/ && (cd $D && WATCOM=$W PATH=$W/binl64:$PATH INCLUDE=$W/h wcl -q -bt=dos -ms -0 ipxt.c) && cp $D/ipxt.exe $D/root/GOG/TEST/IPXT.EXE && cp $D/ipxt.exe $D/box/IPXT.EXE || exit 1
cp "$XGEM"/dist/PC/XGEM/*.{PRG,APP} $D/root/XGEM/; cp build/games/GAMES.APP $D/root/GAMES/
printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' 'run=1,C:\GAMES\GAMES.APP' > $D/root/XGEM/XGEM.CNF
printf '11\t1985\tD\t7\tTest\r\n' > $D/root/GAMES/GAMES.TXT; printf 'folder=C:\\GOG\\\r\n' > $D/root/GAMES/GAMES.CNF; printf '11 77 ok' > $D/root/GOG/TEST/GOG.VER
c() { printf '[autoexec]\r\n@echo off\r\nmount C ".."\r\nc:\r\n%s\r\nexit\r\n' "$2" > $D/root/GOG/TEST/dosboxT_$1.conf; }
c single 'IPXT ALONE 3'; c server $'ipxnet startserver\r\nIPXT GEM 14'; c client $'ipxnet connect 127.0.0.1\r\nIPXT GEM 14'
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
go() { NET=e1000 NETDEV="${NETDEV:-user}" ACC=$D/root DEPTH=16 RES=800x600 CORNER=low BOOT="mint xgem net" WAIT=18 timeout 150 tests/gem68.py "$1" $D/none NONE.PRG "${@:2}" > /dev/null 2>&1
	mtype -i build/test-m68k/gem/$1.img@@1048576 ::GOG/TEST/IPX.TXT 2>/dev/null | tr -d '\r'; }
export ALERT=${ALERT:-}
python3 tests/ipx/router.py serve $D/router.txt 62 & r=$!
got=$(go ipx-h key:down key:ret wait:2 key:ret wait:2 shot:a move:400,323 click wait:2 shot:b move:400,340 click wait:4 shot:c key:ret wait:26 shot:d); echo "    $got"
wait $r; echo "    $(tr '\n' ' ' < $D/router.txt)"
[[ $got == "GEM: node "*"heard GEM "* ]] && grep -Eq '^\(1, ([0-9]+), \1, 7200\)' $D/router.txt; say $? "the launcher opens the router's port and is the host"
code=$(python3 $P code 10.0.2.2 2150)
python3 $P host 2150 $code 60 > $D/peer.txt & r=$!
got=$(go ipx-j key:down key:ret wait:2 key:ret wait:2 move:471,323 click wait:2 "type:$(echo ${code//-/} | tr A-Z a-z)" wait:1 shot:a key:ret wait:28 shot:b); echo "    $got"; wait $r; echo "    $(cat $D/peer.txt)"
[[ $got =~ "bad 0, ".*"heard GEM "([0-9]+)" PY "([0-9]+) ]] && [ ${BASH_REMATCH[2]} -gt 60 ] && grep -q "'GEM': [6-9][0-9].*readable on the way 0" $D/peer.txt; say $? "it joins with an invitation, typed in small letters, and nobody can disturb it"
exit $((fails > 0))
