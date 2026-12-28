#!/usr/bin/env python3
"""tools/remote.py COMMAND ...: look at and work a PC that runs gem4x86 with the boot word remote=KEY.

  info                      what it is: version, screen, processor, PCI devices
  log [follow]              the kernel's messages, also after a panic
  shot FILE.png             the screen
  type "TEXT" | key NAME .. | move DX DY | click [left|right] | double
  ls C:\\ | get C:\\FILE [HERE] | put HERE C:\\FILE | rm C:\\FILE | mv C:\\A C:\\B | mkdir C:\\DIR
  peek ADDR [COUNT] [1|2|4] | poke ADDR VALUE [1|2|4] | in PORT [1|2|4] | out PORT VALUE [1|2|4]
  pci [B:D.F] | pciw B:D.F REG VALUE | cpuid [LEAF] [SUB]
  kernel [build/pc/tos.elf] try a new kernel: it is started once; the start after that is the old one again
  keep                      the kernel that is being tried stays
  reboot | wait             start again | until it answers

Address: --ip A.B.C.D or TOSX_IP, or else found by a broadcast. Key: TOSX_KEY or remote.key.
The protocol is in arch/pc/net/remote.c."""
import os, select, socket, struct, sys, time, zlib

M = (1 << 64) - 1
def sip(key, data, extra):
    k0, k1 = struct.unpack("<QQ", key)
    v0, v1, v2, v3 = k0 ^ 0x736f6d6570736575, k1 ^ 0x646f72616e646f6d, k0 ^ 0x6c7967656e657261, k1 ^ 0x7465646279746573
    data = struct.pack("<Q", extra & M) + data
    n = len(data)
    data += bytes(7 - n % 8) + bytes([n & 255])
    def rounds(k):
        nonlocal v0, v1, v2, v3
        for _ in range(k):
            v0 = v0 + v1 & M; v1 = (v1 << 13 | v1 >> 51) & M; v1 ^= v0; v0 = (v0 << 32 | v0 >> 32) & M
            v2 = v2 + v3 & M; v3 = (v3 << 16 | v3 >> 48) & M; v3 ^= v2
            v0 = v0 + v3 & M; v3 = (v3 << 21 | v3 >> 43) & M; v3 ^= v0
            v2 = v2 + v1 & M; v1 = (v1 << 17 | v1 >> 47) & M; v1 ^= v2; v2 = (v2 << 32 | v2 >> 32) & M
    for (m,) in struct.iter_unpack("<Q", data):
        v3 ^= m; rounds(2); v0 ^= m
    v2 ^= 0xFF
    rounds(4)
    return v0 ^ v1 ^ v2 ^ v3

HELLO, PEEK, POKE, IN, OUT, PCIR, PCIW, LOG, KEY, MOUSE, SCREEN, REBOOT, CPUID, STAGE, UNSTAGE, FILE, STATE, PALETTE, SNAP = range(19)
BLOCK, STAGE_SIZE = 1024, 32768

class Dead(Exception): pass

class Link:
    def __init__(self, ip, key, port=4068, quiet=False):
        self.key, self.port, self.nonce, self.seq = key, port, 0, 0
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
        self.ip = ip or "255.255.255.255"

    def hello(self, wait=3.0):
        end = time.time() + wait
        while time.time() < end:
            a, b = struct.unpack("<II", os.urandom(8))
            self.seq += 1
            p = struct.pack("<4s5I", b"TOSr", self.seq, HELLO, a, b, 0)
            self.s.sendto(p + struct.pack("<Q", sip(self.key, p, 0)), (self.ip, self.port))
            until = time.time() + 0.4                           # answers to greetings before this one may come first
            while select.select([self.s], [], [], max(0, until - time.time()))[0]:
                d, who = self.s.recvfrom(2048)
                if len(d) == 72 and d[:4] == b"TOSH" and struct.unpack("<Q", d[-8:])[0] == sip(self.key, d[:-8], a << 32 | b):
                    self.nonce, = struct.unpack("<Q", d[16:24])
                    self.version = d[24:64].rstrip(b"\0").decode("latin-1")
                    self.ip, self.port = who
                    self.seq = 0
                    return True
        raise Dead("no answer")

    def many(self, calls, window=12, wait=4.0):
        """[(op, a, b, c, data)] -> [(result, data)], several under way at once"""
        out, todo, away = [None] * len(calls), list(range(len(calls)))[::-1], {}
        end = time.time() + wait
        while todo or away:
            now = time.time()
            for q, (i, t) in list(away.items()):
                if now - t > (0.04 if calls[i][0] == MOUSE else 0.25):  # (a double-click can't wait)
                    #                             # lost: the same again, by the same number
                    self.send(q, calls[i]); away[q] = (i, now)
            while todo and len(away) < window and self.seq - min(away, default=self.seq) < 50:     # the other side remembers 64
                i = todo.pop(); self.seq += 1
                self.send(self.seq, calls[i]); away[self.seq] = (i, now)
            if not select.select([self.s], [], [], 0.02)[0]:
                if time.time() > end:
                    raise Dead("no answer")
                continue
            d = self.s.recv(2048)
            if len(d) < 24 or d[:4] != b"TOSR" or struct.unpack("<Q", d[-8:])[0] != sip(self.key, d[:-8], self.nonce ^ 0x55):
                continue
            q, r, n = struct.unpack("<III", d[4:16])
            if q in away:
                out[away.pop(q)[0]] = (r, d[16:16 + n])
                end = time.time() + wait
        return out

    def send(self, q, call):
        op, a, b, c, data = (tuple(call) + (0, 0, 0, b"")[len(call) - 1:])
        p = struct.pack("<4s5I", b"TOSr", q, op, a & 0xFFFFFFFF, b & 0xFFFFFFFF, c & 0xFFFFFFFF) + data
        self.s.sendto(p + struct.pack("<Q", sip(self.key, p, self.nonce)), (self.ip, self.port))

    def call(self, op, a=0, b=0, c=0, data=b"", wait=4.0):
        return self.many([(op, a, b, c, data)], 1, wait)[0]

    # ---- what is made of these
    def read(self, a, n, w=4):
        r = self.many([(PEEK, a + i, w, min(BLOCK, n - i), b"") for i in range(0, n, BLOCK)])
        if any(x[0] for x in r): raise Dead(f"{a:08x} can't be read")
        return b"".join(x[1] for x in r)

    def job(self, kind, name, name2="", at=0, n=0, wait=60):
        names = name.encode("latin-1").ljust(64, b"\0") + name2.encode("latin-1").ljust(64, b"\0")
        if len(names) != 128: sys.exit("that name is too long")
        r, _ = self.call(FILE, kind, at, n, names)
        if r == 2: raise Dead("still busy with the command before: the running program must call the system")
        t = time.time(); works = None
        while True:
            waits, res, w, _ = struct.unpack("<iiii", self.call(STATE)[1])
            if not waits: return res
            if time.time() - t > wait: raise Dead("the running program does not call the system, so files can't be reached now")
            time.sleep(0.01)

    def get(self, name):
        out = b""
        while True:
            n = self.job(0, name, at=len(out), n=STAGE_SIZE)
            if n < 0: sys.exit(f"{name}: error {n}")
            out += b"".join(d for _, d in self.many([(UNSTAGE, i, 0, min(BLOCK, n - i), b"") for i in range(0, n, BLOCK)]))
            if n < STAGE_SIZE: return out

    def put(self, name, data):
        for at in range(0, max(1, len(data)), STAGE_SIZE):
            d = data[at:at + STAGE_SIZE]
            r = self.many([(STAGE, i, 0, 0, d[i:i + BLOCK]) for i in range(0, len(d), BLOCK)])
            if any(x[0] for x in r): raise Dead("a block was refused")
            n = self.job(1, name, at=at, n=len(d))
            if n != len(d): sys.exit(f"{name}: " + (f"error {n}" if n < 0 else "the disk is full"))
        if self.get(name) != data: sys.exit(f"{name}: not the same when read back")

    def key_(self, code, e0=False, up=None):
        for u in ([0, 1] if up is None else [up]):
            self.call(KEY, code, (1 if e0 else 0) | (2 if u else 0)); time.sleep(0.03)

SET1 = {}
for row, first in (("1234567890-=", 2), ("qwertyuiop[]", 0x10), ("asdfghjkl;'`", 0x1E), ("\\zxcvbnm,./", 0x2B)):
    for i, c in enumerate(row): SET1[c] = first + i
SET1[" "] = 0x39
SHIFTED = dict(zip('!@#$%^&*()_+{}:"~|<>?', "1234567890-=[];'`\\,./"))
NAMES = dict(ret=(0x1C, 0), esc=(1, 0), tab=(0x0F, 0), bs=(0x0E, 0), space=(0x39, 0), up=(0x48, 1), down=(0x50, 1), left=(0x4B, 1), right=(0x4D, 1),
             ins=(0x52, 1), delete=(0x53, 1), home=(0x47, 1), ctrl=(0x1D, 0), alt=(0x38, 0), shift=(0x2A, 0),
             **{f"f{i}": (0x3A + i, 0) for i in range(1, 11)})

def png(path, w, h, rows):
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(b"".join(b"\0" + r for r in rows))) + chunk(b"IEND", b""))

def shot(k, path):
    ok, d = k.call(SCREEN)
    base, w, h, pitch, bpp, _ = struct.unpack("<6I", d)
    if not ok:                                                  # the text screen
        t = k.read(0xB8000, 4000, 2)
        print("\n".join(bytes(t[r * 160:r * 160 + 160:2]).decode("cp437").rstrip() for r in range(25))); return
    n = w * bpp // 8 + 3 & ~3
    b = k.read(base, pitch * h) if pitch - n < 256 else b"".join(k.read(base + y * pitch, n).ljust(pitch, b"\0") for y in range(h))
    if bpp == 8: pal = [bytes((v >> 16 & 255, v >> 8 & 255, v & 255)) for (v,) in struct.iter_unpack("<I", k.call(PALETTE)[1])]
    rows = []
    for y in range(h):
        l = b[y * pitch:]
        if bpp == 8: r = b"".join(pal[c] for c in l[:w])
        elif bpp == 32: r = bytearray(3 * w); r[0::3], r[1::3], r[2::3] = l[2:4 * w:4], l[1:4 * w:4], l[0:4 * w:4]
        else:
            r = bytearray()
            for (v,) in struct.iter_unpack("<H", l[:2 * w]): r += bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
        rows.append(bytes(r))
    png(path, w, h, rows); print(f"{path}: {w} x {h}, {bpp} bits")

def bdf(s):
    b, r = s.split(":"); d, f = r.split("."); return int(b, 16) << 8 | int(d, 16) << 3 | int(f, 16)

def dump(d, a, w=4):
    f = {1: "<B", 2: "<H", 4: "<I"}[w]
    for i in range(0, len(d), 16):
        print(f"{a + i:08x}: " + " ".join(f"{v:0{2 * w}x}" for (v,) in struct.iter_unpack(f, d[i:i + 16])) + "  " +
              "".join(chr(c) if 32 <= c < 127 else "." for c in d[i:i + 16]))

def devices(k):
    for i, (_, d) in enumerate(k.many([(PCIR, b << 8 | n, 0, 0, b"") for b in range(4) for n in range(256)])):
        v, dev = struct.unpack("<HH", d[:4])
        if not i & 7: many = d[14] & 0x80                       # else the device answers for all eight
        elif not many: continue
        if v not in (0, 0xFFFF): print(f"{i >> 8:02x}:{i >> 3 & 31:02x}.{i & 7} {v:04x}:{dev:04x} class {d[11]:02x}{d[10]:02x}{d[9]:02x} irq {d[60]}")

GRUBENV = "C:\\BOOT\\GRUB\\GRUBENV"
def env(**v): return ("# GRUB Environment Block\n" + "".join(f"{a}={b}\n" for a, b in v.items())).encode().ljust(1024, b"#")

def main(a):
    ip = os.environ.get("TOSX_IP")
    if a[:1] == ["--ip"]: ip, a = a[1], a[2:]
    if not a or a[0] in ("-h", "--help", "help"): return print(__doc__)
    try: key = bytes.fromhex(os.environ.get("TOSX_KEY") or open("remote.key").read().strip())
    except OSError: sys.exit("no key: remote.key (make card writes it) or TOSX_KEY")
    k = Link(ip, key, int(os.environ.get("TOSX_PORT", 4068)))
    num = lambda s: int(s, 16) if not s.lower().startswith("0d") else int(s[2:])
    c, a = a[0], a[1:]
    if c == "wait":
        t = time.time()
        while True:
            try: k.hello(2); return print(f"{k.version} at {k.ip}, after {time.time() - t:.0f} s")
            except (Dead, OSError):
                if time.time() - t > 300: raise
    k.hello()
    if c == "info":
        print(f"{k.version} at {k.ip}")
        ok, d = k.call(SCREEN); s = struct.unpack("<6I", d)
        print(f"screen {s[1]} x {s[2]}, {s[4]} bits at {s[0]:08x}" if ok else "text screen", f"- up {s[5] / 200:.0f} s")
        v = k.call(CPUID, 0)[1]; print("cpu", (v[4:8] + v[12:16] + v[8:12]).decode("latin-1").strip("\0") or "without CPUID", f"{struct.unpack('<I', k.call(CPUID, 1)[1][:4])[0]:08x}")
        devices(k)
    elif c == "log":
        at = 0
        while True:
            at, d = k.call(LOG, at)
            sys.stdout.write(d.decode("latin-1").replace("\r", "")); sys.stdout.flush()
            if not d:
                if a != ["follow"]: break
                time.sleep(0.3)
    elif c == "glide":                                          # what a game shows on a Voodoo 3, whole: glide FILE.png [HOW MANY]
        from PIL import Image
        reg = 0
        for d in range(32):                                     # the card: 121A:0005 or 0003 on bus 0 or 1
            for b in (1, 0):
                d4 = k.call(PCIR, b << 8 | d << 3)[1]
                if d4[:2] == b"\x1a\x12": reg, mem = (x & ~15 for x in struct.unpack_from("<II", d4, 0x10))
        if not reg: sys.exit("no 3dfx card")
        rd = lambda o: struct.unpack("<I", k.read(reg + o, 4))[0]
        for i in range(int(a[1]) if len(a) > 1 else 1):
            cfg, scr, stride, cur, lc = rd(0x5C), rd(0x98), rd(0xE8), rd(0xFC), rd(0x0C)
            if not cfg >> 8 & 1: sys.exit("no game has the card")
            w, h, tb, ls, ss = scr & 0xFFF, scr >> 12 & 0xFFF, (lc & 0x1FFF) * 4096, 1024 << (lc >> 13 & 7), lc >> 16 & 0x7F
            t = ((cur & 0xFFFFFF) - tb) // 4096; at = mem + tb + t // ss * 32 * ls + t % ss * 128
            to, _ = k.call(SNAP, at, ls, h << 16 | w * 2)
            if not to: sys.exit("it can't be copied")
            d = k.read(to, w * 2 * h); o = bytearray()
            for (v,) in struct.iter_unpack("<H", d): o += bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
            n = a[0] if i == 0 else a[0].replace(".png", f"-{i}.png")
            Image.frombytes("RGB", (w, h), bytes(o)).save(n); print(f"{n}: {w} x {h}")
    elif c == "shot": shot(k, a[0])
    elif c == "type":
        for ch in a[0]:
            up = ch.isupper() or ch in SHIFTED; ch = SHIFTED.get(ch, ch.lower())
            if ch == "\n": k.key_(0x1C); continue
            if ch not in SET1: sys.exit(f"no key for {ch!r}")
            if up: k.key_(0x2A, up=0)
            k.key_(SET1[ch])
            if up: k.key_(0x2A, up=1)
    elif c == "key":
        for name in a:                                          # ctrl+c, alt+f4, ret
            ks = [NAMES[x] if x in NAMES else (SET1[x], 0) for x in name.split("+")]
            for x, e in ks: k.key_(x, e, 0)
            for x, e in ks[::-1]: k.key_(x, e, 1)
    elif c == "move":
        x, y = int(a[0]), int(a[1])
        while x or y:
            dx, dy = max(-60, min(60, x)), max(-60, min(60, y)); k.call(MOUSE, 0, dx, dy); x -= dx; y -= dy; time.sleep(0.01)
    elif c in ("click", "double"):
        for _ in range(1 + (c == "double")):
            k.call(MOUSE, 1 if a == ["right"] else 2); time.sleep(0.06); k.call(MOUSE, 0); time.sleep(0.06)
    elif c == "ls":
        m = a[0] if a else "C:\\"
        n = k.job(2, m + "*.*" if m.endswith("\\") else m)
        if n < 0: sys.exit(f"{m}: error {n}")
        for l in b"".join(d for _, d in k.many([(UNSTAGE, i, 0, min(BLOCK, n - i), b"") for i in range(0, n, BLOCK)])).decode("latin-1").splitlines():
            print("     <DIR>" if int(l[:2], 16) & 16 else f"{int(l[3:11], 16):10}", l[12:])
    elif c == "get":
        d = k.get(a[0]); n = a[1] if len(a) > 1 else os.path.basename(a[0].replace("\\", "/")); open(n, "wb").write(d); print(f"{n}: {len(d)} bytes")
    elif c == "put": k.put(a[1], open(a[0], "rb").read()); print(f"{a[1]}: written and checked")
    elif c in ("rm", "mkdir", "mv"):
        r = k.job({"rm": 3, "mv": 4, "mkdir": 5}[c], *a)
        if r < 0: sys.exit(f"error {r}")
    elif c == "peek":
        n, w = num(a[1]) if len(a) > 1 else 64, int(a[2]) if len(a) > 2 else 4; dump(k.read(num(a[0]), max(n, w), w), num(a[0]), w)
    elif c == "poke":
        w = int(a[2]) if len(a) > 2 else 4
        if k.call(POKE, num(a[0]), w, 0, num(a[1]).to_bytes(w, "little"))[0]: sys.exit("there is nothing there")
    elif c == "in": w = int(a[1]) if len(a) > 1 else 1; print(f"{k.call(IN, num(a[0]), w)[0]:0{2 * w}x}")
    elif c == "out": k.call(OUT, num(a[0]), int(a[2]) if len(a) > 2 else 1, num(a[1]))
    elif c == "pci": dump(k.call(PCIR, bdf(a[0]))[1], 0) if a else devices(k)
    elif c == "pciw": k.call(PCIW, bdf(a[0]), num(a[1]), num(a[2]))
    elif c == "cpuid": dump(k.call(CPUID, num(a[0]) if a else 0, num(a[1]) if len(a) > 1 else 0)[1], 0)
    elif c == "kernel":
        import subprocess, tempfile
        with tempfile.NamedTemporaryFile() as t:
            subprocess.run(["llvm-objcopy", "--strip-debug", a[0] if a else "build/pc/tos.elf", t.name], check=True)
            elf = open(t.name, "rb").read()
            if len(a) > 1:                                      # boot words for this start only, in the file
                w, at = (" " + a[1]).encode(), elf.find(b"@WORDS@\0")
                if at < 0 or len(w) > 87: sys.exit("no room for the words")
                elf = elf[:at + 8] + w + elf[at + 8 + len(w):]
            k.put("C:\\BOOT\\TOSNEW.ELF", elf)
        k.put(GRUBENV, env(try_new=1)); k.call(REBOOT); time.sleep(2)
        main(["--ip", k.ip, "wait"]); print("the new kernel runs, this once: remote.py keep makes it the one")
    elif c == "keep":
        k.job(3, "C:\\BOOT\\TOSOLD.ELF")
        if k.job(4, "C:\\BOOT\\TOS.ELF", "C:\\BOOT\\TOSOLD.ELF") < 0 or k.job(4, "C:\\BOOT\\TOSNEW.ELF", "C:\\BOOT\\TOS.ELF") < 0: sys.exit("it could not be renamed: look at ls C:\\BOOT\\")
        print("kept; the one before is C:\\BOOT\\TOSOLD.ELF")
    elif c == "reboot": sys.exit("busy with a file") if k.call(REBOOT)[0] else print("starting again")
    else: sys.exit(__doc__)

if __name__ == "__main__":
    try: main(sys.argv[1:])
    except Dead as e: sys.exit(f"remote.py: {e}")
