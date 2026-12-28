"""stick.py make IMAGE BITS | check IMAGE BEFORE: a Gotek's USB stick as an image for
tests/gotek.sh, and what became of it, read as FlashFloppy does: HXCSDFE.CFG in the
root, its slots, and the first bytes of the image that the current slot points to."""
import os, shutil, struct, subprocess, sys
env = dict(os.environ, MTOOLS_SKIP_CHECK="1")

def make(img, bits):
    top = img + ".d"
    shutil.rmtree(top, ignore_errors=True)
    def f(p, kb):                       # each file is full of its own name
        os.makedirs(os.path.dirname(top + "/" + p), exist_ok=True)
        b = (p + "\n").encode()
        open(top + "/" + p, "wb").write((b * (kb * 1024 // len(b) + 1))[:kb * 1024])
    for i, n in enumerate(["Install, Learn, Utilities 1", "Program 1", "Program 2", "Speller, Thesaurus 1"], 1):
        f("W/Word Perfect 5.1/disk%02d - %s.img" % (i, n), 720)
    f("W/Notes/readme.txt", 1)
    for i in range(1, 60):
        f("G/Game number %d (1989)(Somebody)[a].st" % i, 8)
    f("Boot disk for the PC.img", 360)
    h = bytearray(65536)                # version 2.0: map in sector 2, 1000 slots from 3 on, one drive, slot 0
    h[:12] = b"HXCFECFGV2.0"
    struct.pack_into("<6I", h, 0x40, 2, 1000, 3, 1, 0, 0)
    h[1024] = 0x80
    open(top + "/HXCSDFE.CFG", "wb").write(h)
    open(img, "wb").truncate((26 if bits == "32" else 16) << 20)
    subprocess.run(["mkfs.fat", "-F", bits, "-s", "1" if bits == "32" else "4", img], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for x in sorted(os.listdir(top)):
        subprocess.run(["mcopy", "-s", "-i", img, top + "/" + x, "::"], env=env, check=True)

def check(img, before):
    d, o = open(img, "rb").read(), open(before, "rb").read()
    c = subprocess.run(["mcopy", "-n", "-i", img, "::HXCSDFE.CFG", "-"], env=env, capture_output=True).stdout
    mp, mx, sl, dr, cur, _ = struct.unpack_from("<6I", c, 0x40)
    res, = struct.unpack_from("<H", d, 14)
    root, = struct.unpack_from("<H", d, 17)
    spf = struct.unpack_from("<H", d, 22)[0] or struct.unpack_from("<I", d, 36)[0]
    data = res + d[16] * spf + (root * 32 + 511) // 512
    for i in range(1, mx):
        if c[mp * 512 + i // 8] & (0x80 >> (i & 7)):
            s = c[sl * 512 + i * 64:][:64]
            cl, sz = struct.unpack_from("<II", s, 4)
            is_ = d[(data + (cl - 2) * d[13]) * 512:][:100].split(b"\n")[0].decode()
            print("*" if i == cur else " ", i, s[:3].decode().rstrip("\0"), sz, s[12:].split(b"\0")[0].decode(), "=", is_)
    at = d.find(c[:512])
    diff = [i for i in range(0, len(d), 512) if d[i:i + 512] != o[i:i + 512]]
    print("only the slot file was written" if diff and all(at <= i < at + 65536 for i in diff) else "WRITTEN ELSEWHERE, or nothing")

(make if sys.argv[1] == "make" else check)(*sys.argv[2:])
