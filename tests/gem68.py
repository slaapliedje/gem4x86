#!/usr/bin/env python3
"""gem68.py NAME DIR PROG [ACTION ...]: boot gem4x86's desktop with a 68k (or
native) GEM program from DIR (copied to C:\\APP) as the autorun program, do the
actions and take screenshots. A PROG.ACC is loaded as an accessory from C:\\.
Output: build/test-m68k/gem/NAME[-shot].png.

Actions:  move:X,Y   click[:N]   rclick   key:NAME (QEMU's sendkey)   type:TEXT
          drag:X,Y (button down, move, up)   slow:X,Y (the same in small steps)   wait:SECONDS   shot:NAME
          until:TEXT (on the console, 10 minutes at most)
Environment: X32=1 long mode; ACC=DIR a directory for C:\\ (accessories), HOLES=N it comes in pieces; BOOT more boot words; DEPTH 8, 16 or 32; RES (640x480);
GDOS=1 puts XGDOS (make xgdos) in C:\\AUTO, GDOS=DIR also DIR's files (ASSIGN.SYS ...) in C:\\;
SMOOTH=1 with GDOS puts XGDOSHI there instead, for smoothed text;
WAIT seconds before the first action (6); TAIL how much of the console's
output to print (1500); PRN=FILE what is sent to the printer port;
MACHINE=q35 a PC with SATA disks (AHCI) instead of IDE;
DISK2=IMAGE a second disk (its partitions follow C:);
CD=IMAGE a CD (the action cd:IMAGE changes it, cd:none takes it out), "no drive" (QEMU has an empty one);
FLOPPY=IMAGE a disk in A: (the action floppy:IMAGE puts in another one, IMAGE:ro a protected one);
WAV=FILE a sound card, and what it plays (48 kHz);
DISPLAY_QEMU=1 no actions, but a window to use it in, with sound."""
import os, socket, subprocess, sys, time
from PIL import Image

name, src, prog, actions = sys.argv[1], sys.argv[2], sys.argv[3].upper(), sys.argv[4:]
x32 = os.environ.get("X32") == "1"
out = "build/test-m68k/gem"
os.makedirs(out, exist_ok=True)
base = f"{out}/{name}"
img, sock, log = base + ".img", base + ".sock", base + ".log"
env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
fs = img + "@@1048576"

def sh(*a, **k):
    return subprocess.run(a, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **k)

sh("tests/mkdisk.sh", img, "build/apps64" if x32 else "build/apps", check=True)
sh("mdel", "-i", fs, "::ACCTEST.ACC")
sh("mmd", "-i", fs, "::APP")
sh("mcopy", "-s", "-o", "-Q", "-i", fs, *[os.path.join(src, f) for f in os.listdir(src)], "::APP")
acc = os.environ.get("ACC")
if os.environ.get("HOLES"):             # what follows is written in pieces
    n = int(os.environ["HOLES"])
    with open(base + ".hole", "wb") as f:
        f.write(bytes(40960))
    for i in range(2 * n):
        sh("mcopy", "-i", fs, base + ".hole", "::H%d.TMP" % i, check=True)
    sh("mdel", "-i", fs, *["::H%d.TMP" % i for i in range(0, 2 * n, 2)], check=True)
if acc:
    sh("mcopy", "-s", "-o", "-Q", "-i", fs, *[os.path.join(acc, f) for f in os.listdir(acc)], "::")
if prog.endswith(".ACC"):               # a desk accessory: all of DIR goes to C:\
    sh("mcopy", "-s", "-o", "-Q", "-i", fs, *[os.path.join(src, f) for f in os.listdir(src)], "::")
else:
    with open(base + ".inf", "wb") as f:
        f.write(b"#Z 01 C:\\APP\\" + prog.encode() + b"@\r\n")
    sh("mcopy", "-o", "-i", fs, base + ".inf", "::NEWDESK.INF", check=True)
# A kernel without Atari's AES: XGEM starts the program, unless ACC has an XGEM of its own.
gdos = os.environ.get("GDOS")
kernel = os.environ.get("KERNEL") or ("build/pc64/tos.elf" if x32 else "build/pc/tos.elf")
free = b"no Atari in here" in open(kernel, "rb").read()
if free and not (acc and os.path.isdir(os.path.join(acc, "XGEM"))):
    xg = os.path.join(os.environ.get("XGEM", "third_party/xgem"), "dist/PC64/XGEM" if x32 else "dist/PC/XGEM")
    sh("mdeltree", "-i", fs, "::XGEM")
    sh("mmd", "-i", fs, "::XGEM")
    sh("mcopy", "-o", "-i", fs, *[os.path.join(xg, f) for f in os.listdir(xg) if not f.endswith(".elf")], "::XGEM", check=True)
    run = "C:\\" + prog if prog.endswith(".ACC") else "C:\\APP\\" + prog
    with open(base + ".cnf", "wb") as f:
        f.write(("shell=C:\\XGEM\\XDESK.APP\r\ndesktops=all\r\nworkspace=8192,,,Main,tos4\r\nrun=1," + run + "\r\n" + ("gdos=C:\\GEMSYS\\XGDOS.PRG\r\n" if os.environ.get("GDOS") else "") + "".join("run=1,C:\\%s\r\n" % f for f in (os.listdir(acc) if acc else []) if f.upper().endswith(".ACC"))).encode())
    sh("mcopy", "-o", "-i", fs, base + ".cnf", "::XGEM/XGEM.CNF", check=True)
    os.environ["BOOT"] = "mint xgem " + os.environ.get("BOOT", "")
if free:
    os.environ["DEPTH"] = os.environ["DEPTH"] if os.environ.get("DEPTH") in ("16", "32") else "16"
gdos = os.environ.get("GDOS")
if gdos:
    xg = os.environ.get("XGDOS", "none")
    for d in ("AUTO", "GEMSYS", "PRINTS", "DRIVERS"):
        sh("mmd", "-i", fs, "::" + d)
    sh("mcopy", "-o", "-i", fs, f"build/xgdos/{'x32' if x32 else 'i386'}/XGDOS{'HI' if os.environ.get('SMOOTH') == '1' else ''}.PRG", "::GEMSYS/XGDOS.PRG" if free else "::AUTO", check=True)
    sh("mcopy", "-o", "-i", fs, xg + "/ASSIGN.SYS", "::", check=True)
    sh("mcopy", "-o", "-i", fs, *[f"{xg}/GEMSYS/{f}" for f in os.listdir(xg + "/GEMSYS") if f.endswith(".SPD")], "::GEMSYS", check=True)
    if os.path.isdir(gdos):
        sh("mcopy", "-s", "-o", "-Q", "-i", fs, *[os.path.join(gdos, f) for f in os.listdir(gdos)], "::")
for f in (sock,):
    if os.path.exists(f):
        os.unlink(f)
open(log, "w").close()
# sound: recorded to WAV=FILE, or to the PC's own output with DISPLAY_QEMU
if os.environ.get("WAV"):
    sound = "wav,id=snd,path=" + os.environ["WAV"]
elif os.environ.get("DISPLAY_QEMU"):
    sound = "pipewire,id=snd" if os.path.exists(os.environ.get("XDG_RUNTIME_DIR", "") + "/pipewire-0") else "pa,id=snd"
else:
    sound = ""
sound = ["-audiodev", sound, "-device", "intel-hda", "-device", "hda-output,audiodev=snd"] if sound else []
qemu = subprocess.Popen([
    "qemu-system-x86_64" if x32 else "qemu-system-i386", "-kernel",
    kernel, "-append",
    "gem tee %s fb=%sx%s" % (os.environ.get("BOOT", ""), os.environ.get("RES", "640x480"), os.environ.get("DEPTH", "8")),
    *(["-M", os.environ["MACHINE"]] if os.environ.get("MACHINE") else []),
    *(["-nodefaults", "-vga", "std"] if os.environ.get("CD") == "no drive" else []),
    "-m", os.environ.get("MEM", "64"), "-rtc", "base=localtime", "-drive", f"file={img},format=raw,if=ide,index=0",
    *(["-drive", "file=" + os.environ["FLOPPY"] + ",format=raw,if=floppy,index=0"] if os.environ.get("FLOPPY") else []),
    *(["-drive", "file=" + (os.environ["CD"] if os.environ["CD"] != "none" else "") + ",if=ide,index=2,media=cdrom,id=cd"] if os.environ.get("CD", "no drive") != "no drive" else []),
    *(["-drive", "file=" + os.environ["DISK2"] + ",format=raw,if=ide,index=1"] if os.environ.get("DISK2") else []),
    *([] if os.environ.get("DISPLAY_QEMU") else ["-display", "none"]), "-no-reboot", "-debugcon", "file:" + log,
    *sound,
    *(["-netdev", os.environ.get("NETDEV", "user") + ",id=n", "-device", os.environ["NET"] + ",netdev=n", *(["-object", "filter-dump,id=d,netdev=n,file=" + os.environ["PCAP"]] if os.environ.get("PCAP") else [])] if os.environ.get("NET") else []),
    *(["-parallel", "file:" + os.environ["PRN"]] if os.environ.get("PRN") else []),
    *os.environ.get("QEMU_MORE", "").split(),
    "-monitor", f"unix:{sock},server,nowait"], stderr=subprocess.DEVNULL)

def console():
    t = open(log, "rb").read().decode("latin-1").replace("\r", "")
    i = t.find("XGEM: starting") + 4 if free and "XGEM: starting" in t else t.find("the desktop starts")
    if gdos and i >= 0 and "AUTO:" in t:
        return t[t.rfind("\n", 0, t.find("AUTO:")) :]
    return t[i + 19:] if i >= 0 else None

def mon(*cmds, gap=0.05):
    s = socket.socket(socket.AF_UNIX); s.connect(sock); s.settimeout(1)
    def prompt():                       # QEMU has done it (hanging up earlier loses commands)
        b = b""
        try:
            while not b.endswith(b"(qemu) "): b += s.recv(4096) or b"(qemu) "
        except OSError: pass
    prompt()
    for c in cmds:
        t = time.time(); s.sendall((c + "\n").encode()); prompt(); time.sleep(max(0, gap - (time.time() - t)))
    s.close()

if os.environ.get("DISPLAY_QEMU"):
    sys.exit(qemu.wait())
pos = [0, 0]
def move(x, y):
    cmds = []
    while pos != [x, y]:
        dx, dy = (max(-100, min(100, a - b)) for a, b in zip((x, y), pos))
        cmds.append("mouse_move %d %d" % (dx, dy)); pos[0] += dx; pos[1] += dy
    if cmds:
        mon(*cmds)
    time.sleep(0.3)

def shot(n):
    ppm = base + ".ppm"
    mon("screendump " + ppm, gap=0.6)
    Image.open(ppm).convert("RGB").save(f"{out}/{name}{'-' + n if n else ''}.png")
    os.unlink(ppm)

KEYS = {"/": "slash", " ": "spc", ".": "dot", "\\": "backslash", ":": "shift-semicolon", "-": "minus", "*": "shift-8", ",": "comma", "\n": "ret"}
try:
    end = time.time() + 40
    while console() is None and time.time() < end:
        time.sleep(0.2)
    time.sleep(max(float(os.environ.get("WAIT", "6")), float(os.environ.get("LEAST", "9")) if free else 0))     # XGEM takes longer
    if os.environ.get("MOUSE"): mon("mouse_set " + os.environ["MOUSE"])       # the PS/2 one is 2, when QEMU_MORE has another pointer
    if (os.environ.get("CORNER") or ("low" if free else "")) == "low":   # to a corner: from here positions are known. (At the top the menu
        mon(*["mouse_move -100 100"] * 14)  # drops down under the pointer, and takes the first click to close)
        pos[:] = [0, int(os.environ.get("RES", "640x480").split("x")[1]) - 1]
    else: mon(*["mouse_move -100 -100"] * 10)
    for a in actions:
        op, _, arg = a.partition(":")
        if op == "move":    move(*map(int, arg.split(",")))
        elif op == "until":     # the program says it is done
            t0 = time.time()
            while arg not in open(log, "rb").read().decode("latin-1") and time.time() - t0 < 600: time.sleep(1)
            time.sleep(2)
        elif op == "click": mon(*["mouse_button 1", "mouse_button 0"] * int(arg or 1), gap=0.04); time.sleep(0.8)
        elif op == "floppy": mon("change floppy0 " + arg.removesuffix(":ro") + " raw" + (" read-only" if arg.endswith(":ro") else " read-write")); time.sleep(1)
        elif op == "cd": mon("eject -f cd" if arg == "none" else "change cd " + arg); time.sleep(1)
        elif op == "slow":      # button down, there in steps of 8 pixels, up
            x, y = map(int, arg.split(",")); x0, y0 = pos; n = max(abs(x - x0), abs(y - y0)) // 8 or 1
            mon("mouse_button 1", gap=0.3)
            for i in range(1, n + 1):
                tx, ty = x0 + (x - x0) * i // n, y0 + (y - y0) * i // n
                mon("mouse_move %d %d" % (tx - pos[0], ty - pos[1]), gap=0.04); pos[:] = [tx, ty]
            mon("mouse_button 0"); time.sleep(0.5)
        elif op == "wheel": mon(*["mouse_move 0 0 %d" % (1 if int(arg) > 0 else -1)] * abs(int(arg)), gap=0.1); time.sleep(0.3)
        elif op == "rclick": mon("mouse_button 2", "mouse_button 0", gap=0.1); time.sleep(0.8)
        elif op == "drag":
            mon("mouse_button 1", gap=0.4); move(*map(int, arg.split(","))); mon("mouse_button 0"); time.sleep(0.5)
        elif op == "key":   mon("sendkey " + arg.replace("@", " "), gap=0.3)
        elif op == "type":
            for ch in arg: mon("sendkey " + KEYS.get(ch, "shift-" + ch.lower() if ch.isupper() else ch), gap=0.12)
        elif op == "wait":  time.sleep(float(arg))
        elif op == "mon":   mon(arg.replace("@", " "), gap=0.3)
        elif op == "shot":  shot(arg)
        else: sys.exit("unknown action " + a)
    shot("")
finally:
    qemu.kill()
print("== " + name)
print("".join(c for c in ("(no desktop)" if console() is None else console()) if c == "\n" or " " <= c < "\x7f").strip()[-int(os.environ.get("TAIL","1500")):])
