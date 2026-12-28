#!/bin/sh
# Loops that wait for an interrupt to change a variable: if it is not volatile
# the compiler reads it once and the wait becomes a jump to itself, which hangs
# the system. Only the deliberate dead ends below may be such a jump.
# usage: tests/spin.sh KERNEL.elf
bad=$(llvm-objdump -d --no-show-raw-insn "$1" | awk '
	/^[0-9a-f]+ </ { f = $2 }
	/jmp\t/ { a = $1; sub(":", "", a); t = $3; sub("0x", "", t); if (a == t) print f }' |
	grep -vE '<(panic|panic1|wm_update|mwait)>:')
if [ -n "$bad" ]; then echo "FAIL spin: endless waits in" $bad; exit 1; fi
echo "PASS spin"
