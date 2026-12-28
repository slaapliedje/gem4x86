"""What a Mac's SMC knows: temperatures, fans, battery. python3 tools/macsmc.py IP (reads only)"""
import sys, os, time, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import remote as R
k = R.Link(sys.argv[1], bytes.fromhex(open(os.path.dirname(os.path.abspath(__file__)) + "/../remote.key").read().strip())); k.hello()
def i(p): return k.call(R.IN, p, 1)[0]
def o(p, v): k.call(R.OUT, p, 1, v)
def wait(val, mask):
    for _ in range(60):
        if i(0x304) & mask == val: return True
    return False
def send(v, p): return wait(0, 2) and wait(4, 4) and (o(p, v), True)[1]
def read(key, n):
    if not wait(0, 4):                                  # busy with something half asked
        return None
    if not wait(0, 2): return None
    o(0x304, 0x10)
    for c in key.encode() + bytes([n]):
        if not send(c, 0x300): return None
    d = b""
    for _ in range(n):
        if not wait(5, 5): return None
        d += bytes([i(0x300)])
    for _ in range(16):
        if not i(0x304) & 1: break
        i(0x300)
    return d
def temp(key):
    d = read(key, 2); return None if not d else struct.unpack(">h", d)[0] / 256
for key, what in (("TC0D", "processor, inside"), ("TC0P", "processor, beside it"), ("TG0D", "graphics chip 1, inside"), ("TG0P", "graphics chip 1, beside it"), ("TG0H", "graphics heat sink"),
                  ("TN0D", "chipset, inside"), ("TN0P", "chipset, beside it"), ("Tm0P", "memory"), ("Th1H", "heat pipe"), ("Th2H", "heat pipe 2"), ("TB0T", "battery"), ("TB1T", "battery 2"),
                  ("Ts0P", "palm rest"), ("TA0P", "air")):
    t = temp(key)
    if t is not None and 0 < t < 128: print(f"{t:6.1f} C  {what}")
n = read("FNum", 1)
for f in range(n[0] if n else 0):
    v = [read(f"F{f}{x}", 2) for x in ("Ac", "Mn", "Mx")]
    print(f"fan {f}: " + " ".join("?" if not x else f"{w} {struct.unpack('>H', x)[0] / 4:.0f}" for w, x in zip(("now", "least", "most"), v)) + " rpm")
def num(key, n, sign=False):
    d = read(key, n); return None if not d else int.from_bytes(d, "big", signed=sign)
rm, fc, mv, ma, cyc, st = num("B0RM", 2), num("B0FC", 2), num("B0AV", 2), num("B0AC", 2, True), num("B0CT", 2), num("BSIn", 1)
print("battery:", f"{rm} of {fc} mAh ({100 * rm // fc if rm is not None and fc else '?'}%), {mv} mV, {ma} mA, {cyc} charges, flags {st if st is None else format(st, '08b')}, charger {num('ACID', 8)}, {num('ACPW', 2)}")
