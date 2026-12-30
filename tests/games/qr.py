"""apps/games/qr.c against a reader of others (zbarimg): every length it can do, and with squares spoiled. qr.py QR-PROGRAM"""
import random, subprocess, sys
rnd = random.Random(1); bad = 0
def pbm(t):
    r = subprocess.run([sys.argv[1], t], capture_output=True, text=True); return r.stdout if r.returncode == 0 else None
def read(p):
    r = subprocess.run(["zbarimg", "-q", "--raw", "-Sdisable", "-Sqrcode.enable", "pbm:-"], input=p.encode(), capture_output=True); return r.stdout.decode().rstrip("\n")
sizes = set()
for n in range(1, 85):
    t = "".join(rnd.choice("ABCDEFGHJKLMNPQRSTUVWXYZ23456789abcdef:/.?=&-") for _ in range(n)); p = pbm(t)
    sizes.add(p.split()[1]) if p else 0
    if not p or read(p) != t: bad += 1; print("length", n)
if pbm("x" * 85) is not None: bad += 1; print("85 is too long")
t = "http://192.168.100.200/ABCDEFGHJK"; head, dim, *rows = pbm(t).splitlines(); m = [list(r) for r in rows]
for y in range(17 * 4, 20 * 4):                 # a smudge of 3 by 5 squares among the data
    for x in range(16 * 4, 21 * 4): m[y][x] = "1"
if read("\n".join([head, dim, *map("".join, m)]) + "\n") != t: bad += 1; print("not readable with a smudge")
print("   ", len(sizes), "sizes"); sys.exit(bad > 0 or len(sizes) != 5)
