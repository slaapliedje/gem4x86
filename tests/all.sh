#!/bin/bash
# All of the tests, in QEMU, one group after the other: about an hour. Logs in build/tests/.
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/tests; bad=0
while read -r t; do
	n=$(echo "$t" | tr ' /' '__'); timeout "${LIMIT:-2400}" $t > "build/tests/$n.log" 2>&1 < /dev/null; rc=$?
	echo "$t: $(grep -ac '^PASS' "build/tests/$n.log") passed, $(grep -ac '^FAIL' "build/tests/$n.log") failed$([ $rc = 124 ] && echo ', STOPPED BEFORE ITS END')"
	grep -a '^FAIL\|^SKIP' "build/tests/$n.log" && bad=1
	[ $rc = 0 ] || { bad=1; echo "   (it ended with error $rc: build/tests/$n.log)"; }
done << 'END'
tests/m68k.sh i386
tests/xgem.sh
tests/cpanel.sh
tests/gemdos.sh
tests/fat.sh i386
tests/floppy.sh i386
tests/gotek.sh
tests/cd.sh i386
tests/cdimage.sh i386
tests/net.sh i386
tests/dos.sh
tests/win.sh
python3 tests/usb.py
python3 tests/hotplug.py
python3 tests/sermouse.py
python3 tests/stick.py
python3 tests/sound.py
python3 tests/remote.py
python3 tests/cable.py
python3 tests/fallback.py
tests/games.sh
tests/ipx.sh
END
exit $bad
