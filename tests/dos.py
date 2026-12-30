#!/usr/bin/env python3
"""tests/dos.py NAME DIR [ACTION ...]: gem4x86's shell with DIR's files in C:\\, for DOS programs.
Actions: type:TEXT (and Return)   text:TEXT   key:NAME   wait:SECONDS   until:TEXT (on the console)
         shot:NAME (build/test-dos/NAME-SHOT.png)   at:X,Y   double:   move:DX,DY   button:N (1 left, 0 up)
Environment: SIZE=MB a bigger C:; DEPTH, RES, BOOT, DISPLAY_QEMU=1 a window to use it in, WAV=FILE, MEM."""
import os, socket, subprocess, sys, time
from PIL import Image
name, d, acts = sys.argv[1], sys.argv[2], sys.argv[3:]
E = os.environ; b = "build/test-dos/" + name
os.makedirs("build/test-dos", exist_ok=True)
env = dict(E, MTOOLS_SKIP_CHECK="1")
def sh(*a): subprocess.run(a, env=env, stderr=subprocess.DEVNULL)
fs = b + ".img@@1048576"
if E.get("SIZE"):                               # one big FAT16 partition instead of the small test disk
    import struct
    n = int(E["SIZE"]) * 2048
    with open(b + ".img", "wb") as f:
        f.truncate((n + 2048) * 512); m = bytearray(512); m[510:] = b"\x55\xaa"
        m[0x1BE:0x1CE] = struct.pack("<8BII", 0x80, 32, 33, 0, 6, 254, 255, 255, 2048, n); f.write(m)
    subprocess.run(["mkfs.fat", "-F", "16", "--offset", "2048", b + ".img", str(n // 2)], check=True, stdout=subprocess.DEVNULL)
    sh("mcopy", "-i", fs, "build/apps/SHELL.PRG", "::")
else:
    subprocess.run(["tests/mkdisk.sh", b + ".img", "build/apps"], check=True)
sh("mdel", "-i", fs, "::TEST.BAT", "::HELLO.TXT", "::ACCTEST.ACC", "::SCRATCH.BIN")
sh("mcopy", "-s", "-o", "-Q", "-i", fs, *[os.path.join(d, f) for f in os.listdir(d)], "::")
for f in (b + ".sock",):
    if os.path.exists(f): os.unlink(f)
open(b + ".log", "w").close()
show = E.get("DISPLAY_QEMU")
snd = ["-audiodev", "wav,id=snd,path=" + E["WAV"] if E.get("WAV") else "pa,id=snd", "-device", "intel-hda", "-device", "hda-output,audiodev=snd"] if show or E.get("WAV") else []
q = subprocess.Popen(["qemu-system-i386", "-vga", "std,retrace=precise", "-m", E.get("MEM", "64"), "-kernel", "build/pc/tos.elf", "-append",
    "tee fb=%sx%s %s" % (E.get("RES", "640x480"), "16" if "gem" in E.get("BOOT", "").split() and E.get("DEPTH", "8") == "8" else E.get("DEPTH", "8"), E.get("BOOT", "")), "-rtc", "base=localtime",
    "-drive", f"file={b}.img,format=raw,if=ide", *([] if show else ["-display", "none"]), "-no-reboot",
    "-debugcon", "file:" + b + ".log", *snd, "-monitor", f"unix:{b}.sock,server,nowait"], stderr=subprocess.DEVNULL)
def con(): return open(b + ".log", "rb").read().decode("latin-1").replace("\r", "")
def until(t, s):
    e = time.time() + s
    while t not in con() and time.time() < e and q.poll() is None: time.sleep(.2)
    return t in con()
KEYS = {" ": "spc", ".": "dot", "\\": "backslash", ":": "shift-semicolon", "/": "slash", "-": "minus", ",": "comma",
        "=": "equal", ";": "semicolon", "'": "apostrophe", "*": "shift-8", "?": "shift-slash", "_": "shift-minus"}
gem = "gem" in E.get("BOOT", "").split()
ok = until("the desktop starts" if gem else "Type help", 40)
if gem: time.sleep(4)
start = len(con())
if ok and not show:
    s = socket.socket(socket.AF_UNIX); s.connect(b + ".sock"); s.settimeout(.01); time.sleep(1)
    def m(c, g=.08):
        s.sendall((c + "\n").encode()); time.sleep(g)
        try: s.recv(65536)
        except OSError: pass
    def text(t):
        for ch in t: m("sendkey " + (KEYS.get(ch) or ("shift-" + ch.lower() if ch.isupper() else ch)))
    w, h = map(int, E.get("RES", "640x480").split("x")); pos = [w // 2, h // 2]
    for a in acts:
        k, _, v = a.partition(":")
        if k == "type": text(v); m("sendkey ret")
        elif k == "text": text(v)
        elif k == "key": m("sendkey " + v)
        elif k == "wait": time.sleep(float(v))
        elif k == "until":
            if not until(v, 120): print("did not see", v)
        elif k == "at":                 # the mouse to X,Y; the desktop has it in the middle at first
            to = list(map(int, v.split(",")))
            while pos != to:
                dx, dy = (max(-100, min(100, to[i] - pos[i])) for i in (0, 1)); m(f"mouse_move {dx} {dy}", .05); pos[0] += dx; pos[1] += dy
            time.sleep(.3)
        elif k == "double":
            for i in (1, 0, 1, 0): m(f"mouse_button {i}", .04)
        elif k == "move": m("mouse_move " + v.replace(",", " "))
        elif k == "button": m("mouse_button " + v)
        elif k == "shot":
            p = f"{b}-{v}"; m(f"screendump {p}.ppm", .6); Image.open(p + ".ppm").save(p + ".png"); os.unlink(p + ".ppm")
    m("quit")
    print(con()[start:][-int(E.get("TAIL", "2500")):])
q.wait()
