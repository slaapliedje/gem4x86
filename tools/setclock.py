"""Sets a remote PC's clock to this one's: python3 tools/setclock.py IP [TOS.ELF that runs there]"""
import sys, time, struct, subprocess, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import remote as R
k = R.Link(sys.argv[1], bytes.fromhex(open(os.path.dirname(os.path.abspath(__file__)) + "/../remote.key").read().strip())); k.hello()
def r(n): k.call(R.OUT, 0x70, 1, n); return k.call(R.IN, 0x71, 1)[0]
def w(n, v): k.call(R.OUT, 0x70, 1, n); k.call(R.OUT, 0x71, 1, v)
b = r(0x0B); bcd = (lambda v: v // 10 << 4 | v % 10) if not b & 4 else (lambda v: v)
t = time.localtime(time.time() + 0.5)
w(0x0B, b | 0x82)                                       # hold it; 24 hours
for n, v in ((0, t.tm_sec), (2, t.tm_min), (4, t.tm_hour), (7, t.tm_mday), (8, t.tm_mon), (9, t.tm_year % 100)): w(n, bcd(v))
w(0x0B, (b | 2) & 0x7F)
print("clock:", " ".join(f"{r(n):02x}" for n in (9, 8, 7, 4, 2, 0)))
if len(sys.argv) > 2:                                   # GEMDOS's own, which it read at the start
    s = {l.split()[2]: int(l.split()[0], 16) for l in subprocess.run(["llvm-nm", sys.argv[2]], capture_output=True, text=True).stdout.splitlines() if len(l.split()) == 3 and l.split()[1] == "B"}
    d = (t.tm_year - 1980) << 9 | t.tm_mon << 5 | t.tm_mday; h = t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec // 2
    old = struct.unpack("<HH", k.read(s["time"], 4))
    if s["date"] != s["time"] + 2 or not (old[1] >> 9) < 60: sys.exit("that is not the kernel that runs there")
    k.call(R.POKE, s["time"], 4, 0, struct.pack("<HH", h, d))
    n = struct.unpack("<HH", k.read(s["time"], 4)); print(f"GEMDOS: {(n[1] >> 9) + 1980}-{n[1] >> 5 & 15:02}-{n[1] & 31:02} {n[0] >> 11:02}:{n[0] >> 5 & 63:02}, was {(old[1] >> 9) + 1980}-{old[1] >> 5 & 15:02}-{old[1] & 31:02}")
