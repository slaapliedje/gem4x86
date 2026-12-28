"""mkcd.py DIR: discs for tests/cd.sh, DIR/one.iso (names of 8.3, deep folders, a folder
over several blocks, sizes around a block) and DIR/two.iso (long names), and beside each
what CDTEST must find on it, DIR/one.want: path, size, sum."""
import os, random, shutil, subprocess, sys
D = sys.argv[1]
def disc(name, files, opts):
    top = f"{D}/{name}.d"
    shutil.rmtree(top, ignore_errors=True)
    want = {}
    for p, b in files.items():
        os.makedirs(os.path.dirname(f"{top}/{p}") or top, exist_ok=True)
        open(f"{top}/{p}", "wb").write(b)
        s = 0
        for c in b: s = (s * 31 + c) & 0xFFFFFFFF
        want[p.replace("/", "\\")] = (len(b), s)
    os.makedirs(f"{top}/EMPTY", exist_ok=True)
    subprocess.run(["genisoimage", "-quiet", *opts, "-o", f"{D}/{name}.iso", top], check=True, stderr=subprocess.DEVNULL)
    open(f"{D}/{name}.want", "w").write("".join("%s %d %08x ok\n" % (p, *w) for p, w in sorted(want.items())))
r = random.Random(5)
hello = open("build/apps/HELLO.PRG", "rb").read()
hello64 = open("build/apps64/HELLO.PRG", "rb").read()
f = {"ID.TXT": b"first disc\n", "PROG/HELLO.PRG": hello, "PROG/HELLO64.PRG": hello64, "ZERO.DAT": b""}
for n in (1, 511, 512, 2047, 2048, 2049, 4096, 65536, 1500000): f["SIZES/S%d.DAT" % n] = r.randbytes(n)
for i in range(300): f["MANY/F%03d.TXT" % i] = b"file %d\n" % i
f["A/B/C/D/E/F/DEEP.TXT"] = b"down here\n"
disc("one", f, ["-iso-level", "1"])
f = {"ID.TXT": b"second disc\n", "PROG/HELLO.PRG": hello, "PROG/HELLO64.PRG": hello64}
for i in range(40): f["LONG/A rather long name number %d.text" % i] = b"long %d\n" % i
disc("two", f, ["-iso-level", "4", "-J", "-R"])
