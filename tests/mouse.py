#!/usr/bin/env python3
"""tests/mouse.py SOCK LOG OUTPREFIX W H: drive VMOUSE.PRG through the QEMU
monitor (PS/2 mouse moves and clicks, the Alt-key mouse) and check what it
reports and what the cursor looks like. Exit 0 on success.

QEMU carries what a packet cannot hold into the next one, so every move here
fits in one packet (at most 127)."""
import socket, sys, time
from PIL import Image

sock, log, out, W, H = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5])

def mon(cmd):
    s = socket.socket(socket.AF_UNIX); s.connect(sock); s.settimeout(2)
    try: s.recv(4096)
    except OSError: pass
    s.sendall((cmd + "\n").encode()); time.sleep(0.3)
    try: s.recv(4096)
    except OSError: pass
    s.close()

def lines():
    with open(log, "rb") as f:
        t = f.read().decode("latin-1").replace("\r", "")
    return [l[l.index("VMOUSE"):] for l in t.split("\n") if "VMOUSE" in l and "PRG" not in l]

def wait_for(line, secs=10):
    end = time.time() + secs
    while time.time() < end:
        if line in lines(): return True
        time.sleep(0.1)
    print("  no '%s'" % line); return False

def shot(name):
    time.sleep(0.2)                     # the cursor moves at the next vblank
    mon("screendump %s-%s.ppm" % (out, name))
    time.sleep(0.3)
    return Image.open("%s-%s.ppm" % (out, name)).convert("RGB")

def colour(im, x, y):
    p = im.getpixel((x, y))
    return "black" if max(p) < 16 else "white" if min(p) >= 240 else str(p)

ok = True
def expect(im, name, x, y, want):
    global ok
    got = colour(im, x, y)
    if got != want:
        print("  %s: (%d,%d) is %s, want %s" % (name, x, y, got, want)); ok = False

# The arrow (hot spot 1,0) over the black box: mask-only pixels are white,
# form pixels black.
x, y = W // 2, H // 2
want = ["VMOUSE ready %d %d 0" % (x, y)]
ok &= wait_for(want[0])
esc = "VESC %d %d 5 12 1" % (H // 16, W // 8)     # 8x16 font at 400 lines and more
time.sleep(0.3)
if esc not in open(log, "rb").read().decode("latin-1"):
    print("  no '%s'" % esc); ok = False
a = shot("a")
expect(a, "a", x - 1, y, "white"); expect(a, "a", x, y + 1, "black")
expect(a, "a", x + 1, y + 1, "white"); expect(a, "a", x - 2, y, "black")

mon("mouse_move 40 30"); x += 40; y += 30
want.append("VMOUSE %d %d 0" % (x, y)); ok &= wait_for(want[-1])
b = shot("b")
expect(b, "b", x - 1, y, "white"); expect(b, "b", x, y + 1, "black")
expect(b, "b", W // 2 - 1, H // 2, "black")     # the old place is restored
expect(b, "b", W // 2 + 1, H // 2 + 1, "black")

mon("mouse_button 1"); want.append("VMOUSE %d %d 1" % (x, y))
mon("mouse_button 0"); want.append("VMOUSE %d %d 0" % (x, y))
while x or y:                           # to the top left corner; clipped there
    mon("mouse_move -127 -127"); x = max(0, x - 127); y = max(0, y - 127)
    want.append("VMOUSE %d %d 0" % (x, y))
mon("sendkey alt-right"); want.append("VMOUSE 8 0 0")          # 8 pixels
mon("sendkey shift-alt-down"); want.append("VMOUSE 8 1 0")     # 1 with Shift
mon("mouse_button 2"); want.append("VMOUSE 8 1 2")
mon("mouse_button 0"); want.append("VMOUSE 8 1 0")
want += ["VMOUSE clicks 4", "VMOUSE done"]
ok &= wait_for("VMOUSE done")
if lines() != want:
    print("  reports:", lines()); print("  wanted: ", want); ok = False
sys.exit(0 if ok else 1)
