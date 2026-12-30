#!/usr/bin/env python3
"""The network cable goes out and in (QEMU's set_link), and the address with it (arch/pc/net/net.c, cable):
in the same network the old one is asked for once and kept; in another one, which says nothing or no to it, a new one comes."""
import os, socket, struct, subprocess, sys, threading, time
os.makedirs("build/cable", exist_ok=True); port = 20000 + os.getpid() % 20000; me = b"\x02\0\0\0\0\1"
KERNEL = os.environ.get("KERNEL", "build/pc/tos.elf"); bad = 0
def ck(b): n = sum(struct.unpack(">%dH" % (len(b) // 2), b)); n = (n & 65535) + (n >> 16); return ~(n + (n >> 16)) & 65535
class Lan(threading.Thread):
    net, says_no, log = 77, False, []
    def run(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", port))
        while True:
            f = s.recv(2000); ip = bytes([192, 168, self.net, 1])
            if f[12:14] != b"\x08\0" or f[23] != 17 or f[36:38] != b"\0\x43": continue
            d = f[42:]; kind = d[d.index(b"\x35\x01", 240) + 2]; has = d[12:16]; ours = has == b"\0\0\0\0" or has[2] == self.net
            self.log.append((kind, has[2] if any(has) else 0))
            if not ours and not self.says_no: continue
            r = b"\2" + d[1:16] + (bytes([192, 168, self.net, 50]) if ours else b"\0" * 4) + d[20:240] + bytes([53, 1, 6 if not ours else 2 if kind == 1 else 5, 54, 4, *ip,
                1, 4, 255, 255, 255, 0, 3, 4, *ip, 6, 4, *ip, 51, 4, 0, 0, 14, 16, 255])
            h = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 28 + len(r), 1, 0, 64, 17, 0, ip, b"\xff" * 4)
            s.sendto(b"\xff" * 6 + me + b"\x08\0" + h[:10] + struct.pack(">H", ck(h)) + h[12:] + struct.pack(">HHHH", 67, 68, 8 + len(r), 0) + r, ("127.0.0.1", port + 1))
# a PC without a hard disk, its CD drive empty: no program can be loaded, and TOS says so
try: subprocess.run(["qemu-system-i386", "-m", "64", "-kernel", KERNEL, "-append", "tee", "-display", "none", "-debugcon", "file:build/cable/none.txt"], stderr=subprocess.DEVNULL, timeout=12)
except subprocess.TimeoutExpired: pass
l = open("build/cable/none.txt", errors="replace").read(); ok = "SHELL.PRG ended (-2)" in l and "PANIC" not in l
print("PASS" if ok else "FAIL", "no disk at all: an error, no crash"); bad += not ok
lan = Lan(daemon=True); lan.start(); m = "build/cable/m.sock"
subprocess.run(["tests/mkdisk.sh", "build/cable/hd.img", "build/apps"], check=True, stdout=subprocess.DEVNULL)
if os.path.exists(m): os.unlink(m)
q = subprocess.Popen(["qemu-system-i386", "-m", "64", "-kernel", KERNEL, "-append", "tee net", "-drive", "file=build/cable/hd.img,format=raw,if=ide", "-display", "none", "-debugcon", "file:build/cable/log.txt", "-monitor", f"unix:{m},server,nowait",
    "-netdev", f"dgram,id=n,local.type=inet,local.host=127.0.0.1,local.port={port + 1},remote.type=inet,remote.host=127.0.0.1,remote.port={port}", "-device", os.environ.get("NET", "e1000") + ",netdev=n,id=c"], stderr=subprocess.DEVNULL)
def cable(net=None, no=False):          # out, five seconds, in again
    s = socket.socket(socket.AF_UNIX); s.connect(m); s.sendall(b"set_link c off\n"); time.sleep(5); lan.log.clear()
    if net: lan.net = net
    lan.says_no = no; s.sendall(b"set_link c on\n"); time.sleep(12); s.close(); return list(lan.log)
def say(ok, what, l):
    global bad; print("PASS" if ok else "FAIL", "cable:", what, "" if ok else l); bad += not ok
try:
    time.sleep(12); say(lan.log[-2:] == [(1, 0), (3, 0)], "an address at the start", lan.log)
    l = cable(); say(l == [(3, 77)], "the same network: the same address, asked for once", l)
    l = cable(88); say(l[-2:] == [(1, 0), (3, 0)] and set(l[:-2]) == {(3, 77)}, "another network that says nothing: a new address", l)
    l = cable(99, True); say(l == [(3, 88), (1, 0), (3, 0)], "one that says no: a new address at once", l)
finally: q.kill(); q.wait()
sys.exit(bad)
