#!/bin/bash
# tests/games.sh: the library of games (apps/games): the judgements on this PC, and the window in XGEM on an emulated
# one: which games it lists, counted in the picture's rows, the folder they go to,
# and signing in with a QR code. make test-games.
set -u
cd "$(dirname "$0")/.."
SDK=${TOSX86_SDK:-$PWD/../tosx86-sdk} XGEM=${XGEM:-$PWD/third_party/xgem} D=build/test-games
export MTOOLS_SKIP_CHECK=1
fails=0
say() { if [ "$1" = 0 ]; then echo "PASS games $2"; else echo "FAIL games $2"; fails=$((fails + 1)); fi; }
rm -rf $D; mkdir -p $D/root/XGEM $D/root/GAMES $D/none
cc -Wall -O2 -o $D/match tests/games/match.c apps/games/match.c && $D/match; say $? "what suits which PC"
[ -d "$SDK/build" ] && [ -f "$XGEM/dist/PC/XGEM/XGEM.PRG" ] || { echo "SKIP games window: no SDK or XGEM"; exit $((fails > 0)); }
make -s -j8 games build/games/TGAMES.APP > $D/build.txt 2>&1 || { echo "FAIL games: it does not build"; exit 1; }
cp "$XGEM"/dist/PC/XGEM/*.{PRG,APP} $D/root/XGEM/; cp build/games/GAMES.APP $D/root/GAMES/
printf '1\t1990\tD\t2\tBeta\r\n2\t1980\tD\t1\tGamma\r\n3\t1985\tD\t1\tAlpha\r\n4\t2017\tW\t9000\tDelta\r\n' > $D/root/GAMES/GAMES.TXT
printf '# id, y s or n, remark\r\n2\ty\t\r\n' > $D/root/GAMES/TRIED.TXT
printf '%s\r\n' 'shell=C:\XGEM\XDESK.APP' 'desktops=all' 'workspace=8192,,,Main,tos4' 'run=1,C:\GAMES\GAMES.APP' > $D/root/XGEM/XGEM.CNF
[ -w /dev/kvm ] && export MACHINE=pc,accel=kvm
CORNER=low ACC=$D/root DEPTH=16 BOOT="mint xgem" WAIT=14 timeout 150 tests/gem68.py games-t $D/none NONE.PRG shot:a key:ctrl-a wait:1 shot:b > /dev/null 2>&1
python3 - <<'PY'
import sys
from PIL import Image
def rows(n):                            # lines of text in the list, left of the middle, below the switches
    im = Image.open("build/test-m68k/gem/games-t-%s.png" % n).convert("L"); w, h = im.size
    x = range(40, 90); ink = [sum(im.getpixel((i, y)) < 100 for i in x) for y in range(h)]
    top = max(y for y in range(h // 2) if ink[y] == len(x)); k, on = 0, False
    for y in range(top + 1, h * 3 // 4):
        now = 0 < ink[y] < len(x) - 5
        k += now and not on; on = now
    return k
a, b = rows("a"), rows("b")
print("    rows:", a, b); sys.exit((a, b) != (5, 7))    # two headings and three games; one more of each
PY
say $? "the window lists them, and all of them on demand"
# another folder: a name typed in the file selector, which the next start has again
ACC=$D/root DEPTH=16 CORNER=low BOOT="mint xgem" WAIT=14 timeout 150 tests/gem68.py games-f $D/none NONE.PRG key:ctrl-f wait:2 \
	key:backspace key:backspace key:backspace type:old key:ret wait:2 key:ctrl-d wait:1 shot:a > /dev/null 2>&1
got=$(mtype -i build/test-m68k/gem/games-f.img@@1048576 ::GAMES/GAMES.CNF 2>/dev/null | tr -d '\r'); echo "    $got"
[ "${got^^}" = $'FOLDER=C:\\OLD\\\nSHOW=INSTALLED' ]; say $? "the folder for the games is kept, and what is shown"
mkdir -p $D/s/a $D/s/b/GAME/SUB; touch $D/s/a/AK.EXE $D/s/b/GAME/SUB/wc.exe $D/s/b/GAME.GOG
printf '%s' '{"playTasks":[{"arguments":"-conf \"..\\dosboxNo.conf\""},{"arguments":"-conf \"..\\dosboxA.conf\" -conf \"..\\dosboxA_single.conf\" -c \"exit\"","isPrimary":true}]}' > $D/s/a/goggame-1.info
printf '[sdl]\nfullscreen=true\n[cpu]\ncycles=fixed 4000\n' > $D/s/a/dosboxA.conf; printf '[autoexec]\r\n@echo off\r\nmount C ".."\r\nmount C "..\\\\cloud_saves" -t overlay\r\nc:\r\ncls\r\n\r\nAK -v 2\r\nexit\r\n' > $D/s/a/dosboxA_single.conf
printf '[autoexec]\nmount c ..\\GAME\nimgmount d "..\\GAME.GOG" -t iso -fs iso\nc:\ncd sub\ncd SUB\ncall ..\\RUN.BAT\n' > $D/s/b/dosbox_x.conf
printf '@echo off\r\ncls\r\nnothere\r\nloadfix -32 wc.exe a922 k\r\n' > $D/s/b/GAME/RUN.BAT
cc -w -fsanitize=address,undefined -o $D/start tests/games/start.c apps/games/start.c apps/games/json.c && cc -w -O1 -fsanitize=address,undefined -o $D/json tests/games/json.c apps/games/json.c && $D/json &&
	[ "$($D/start $D/s/a/)" = "1|$D/s/a/AK.EXE|-v 2||fixed 4000" ] && [ "$($D/start $D/s/b/)" = "1|$D/s/b/GAME/SUB/wc.exe|a922 k|$D/s/b/GAME.GOG|" ]; say $? "how a game is started, and how fast"
echo "1207662643 5 ok" > $D/s/a/GOG.VER; echo "77 5 ok" > $D/s/b/GOG.VER
$D/start k $D/s/a/ && grep -q "^hat-left f2" $D/s/a/GEM4X86.CFG && ! $D/start k $D/s/a/ && ! $D/start k $D/s/b/ && [ ! -e $D/s/b/GEM4X86.CFG ]; say $? "a known game gets its joystick keys, once"
# signing in: the QR code is read from the picture, and a phone's part played with the page it leads to
if command -v zbarimg > /dev/null; then
	cc -Wall -O2 -o $D/qr tests/games/qr.c apps/games/qr.c && python3 tests/games/qr.py $D/qr; say $? "QR codes of every length"
	port=$((20000 + $$ % 20000)); shot=build/test-m68k/gem/games-q-a.png; rm -f $shot $D/root/GAMES/GAMES.TXT
	python3 tests/games/gog.py $((port + 1)) $D/gog.txt & gog=$!
	cp build/games/TGAMES.APP $D/root/GAMES/GAMES.APP; echo "http://10.0.2.2:$((port + 1))/" > $D/root/GAMES/TEST.SRV
	NET=e1000 NETDEV="user,hostfwd=tcp:127.0.0.1:$port-:80" ACC=$D/root DEPTH=16 RES=800x600 CORNER=low BOOT="mint xgem net" WAIT=18 timeout 150 tests/gem68.py games-q $D/none NONE.PRG \
		shot:a wait:16 key:ctrl-a wait:1 shot:b key:tab wait:1 key:ret wait:6 shot:c > /dev/null 2>&1 &
	pc=$!
	for i in $(seq 60); do sleep 1; [ -s $shot ] && break; done; sleep 1
	url=$(zbarimg -q --raw $shot); echo "    $url"
	timeout 30 python3 tests/games/phone.py "${url/10.0.2.15/127.0.0.1:$port}" TESTcode_0123456789-abcdefghij; say $? "the page behind the QR code, up to the code"
	wait $pc; kill $gog
	get() { mtype -i build/test-m68k/gem/games-q.img@@1048576 "::GAMES/$1" 2>/dev/null | tr -d '\r'; }
	[ "$(get GAMES.TXT | sort)" = "$(printf '11\t1985\tD\t7\tAlpha\n12\t1998\tG\t7\tBeta\n13\t2017\tD\t7\tGamma\n14\t1997\tN\t7\tDelta')" ]; say $? "the library, and what each game is"
	[ "$(grep -c '^token.*True' $D/gog.txt)" = 1 ] && [ "$(grep -c '^page . True' $D/gog.txt)" = 4 ] && ! grep -q 'False$' <(grep '^[tp]' $D/gog.txt) &&
		! grep -q '^about.*True$' $D/gog.txt && [ "$(grep -c 'v2/games' $D/gog.txt)" = 4 ]; say $? "fetched once more: one sign-in, nothing looked up twice"
	[ "$(get GOG.KEY)" = K1-secret ]; say $? "the key is kept"
	# a game: fetched, and played; then the rest of one of which a part is there
	go() { # name, actions
		python3 tests/games/gog.py $((port + 1)) $D/$1.txt again & gog=$!
		NET=e1000 ACC=$D/root DEPTH=16 RES=800x600 CORNER=low BOOT="mint xgem net" WAIT=18 timeout 150 tests/gem68.py $1 $D/none NONE.PRG "${@:2}" > /dev/null 2>&1
		kill $gog; img=build/test-m68k/gem/$1.img@@1048576
	}
	get GAMES.TXT > $D/root/GAMES/GAMES.TXT; get GOG.KEY > $D/root/GAMES/GOG.KEY
	go games-g key:down key:ret wait:2 shot:a key:ret wait:10 shot:b key:ret wait:6 shot:c
	mdir -b -/ -i $img ::GOG 2>/dev/null | sort > $D/files.txt
	rm -rf $D/got; mkdir $D/got; mcopy -s -n -i $img ::GOG/ALPHA $D/got/ 2>/dev/null
	[ "$(cd $D/got/ALPHA && ls -d * Data/* | sort | tr '\n' ' ')" = "$(printf '%s\n' Data 'Data/Big File.bin' EMPTY.DAT GAME.COM GOG.VER PLAYED.TXT dosboxA.conf goggame-11.info | sort | tr '\n' ' ')" ] &&
		! mdir -b -/ -i $img :: | grep -q EVIL && [ "$(cat $D/got/ALPHA/GOG.VER)" = "11 77 ok" ]; say $? "a game is fetched, without what isn't needed"
	python3 -c 'import random,sys; sys.exit(open(sys.argv[1],"rb").read()!=random.Random(5).randbytes(700000))' "$D/got/ALPHA/Data/Big File.bin" && [ "$(grep -c 'Big File.bin:1 True' $D/games-g.txt)" = 2 ]
	say $? "a damaged piece is fetched again"
	[ "$(cat $D/got/ALPHA/PLAYED.TXT)" = " -x 7" ]; say $? "and it is played, as GOG's settings say"
	mkdir -p $D/root/GOG/ALPHA/Data; printf '11 77' > $D/root/GOG/ALPHA/GOG.VER; head -c 310000 "$D/got/ALPHA/Data/Big File.bin" > "$D/root/GOG/ALPHA/Data/Big File.bin"
	go games-r key:down key:ret wait:2 key:ret wait:9 shot:a
	mcopy -n -i $img "::GOG/ALPHA/Data/Big File.bin" $D/again.bin 2>/dev/null
	cmp -s $D/again.bin "$D/got/ALPHA/Data/Big File.bin" && ! grep -q 'Big File.bin:0' $D/games-r.txt; say $? "the rest of a game is fetched, and no more"
	# and one of the older kind, in one large file, whose largest part comes damaged the first time
	go games-o key:down key:down key:ret wait:2 key:ret wait:16 shot:a key:ret wait:6 shot:b
	rm -rf $D/old; mkdir $D/old; mcopy -s -n -i $img ::GOG/GAMMA $D/old/ 2>/dev/null
	python3 -c 'import random,sys; sys.exit(open(sys.argv[1],"rb").read()!=random.Random(5).randbytes(700000)*8)' $D/old/GAMMA/DATA/BIG.BIN && [ "$(cat $D/old/GAMMA/PLAYED.TXT)" = " -y" ] &&
		[ "$(cat $D/old/GAMMA/GOG.VER)" = "13 4711 ok" ] && [ ! -e $D/old/GAMMA/UNINS000.DAT ] && [ "$(grep -c '^part 5[0-9] ' $D/games-o.txt)" = 2 ]; say $? "a game in GOG's older format"
else echo "SKIP games QR code: no zbarimg"; fi
exit $((fails > 0))
