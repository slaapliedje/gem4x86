"""A pretend network for QEMU (-netdev dgram): 192.168.77.1 gives out 192.168.77.50, knows one name (time.test) and
what time it is: 18:00 on 4 July 2026 in Greenwich. lan.py PORT QEMUPORT LOG"""
import socket, struct, sys
me, ip = b"\x02\0\0\0\0\1", bytes([192, 168, 77, 1])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", int(sys.argv[1])))
log = open(sys.argv[3], "w", buffering=1)
def ck(b):
    n = sum(struct.unpack(">%dH" % (len(b) // 2), b)); n = (n & 65535) + (n >> 16); return ~(n + (n >> 16)) & 65535
def out(f): s.sendto(f.ljust(60, b"\0"), ("127.0.0.1", int(sys.argv[2])))
def udp(mac, to, sp, dp, d):
    h = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 28 + len(d), 1, 0, 64, 17, 0, ip, to)
    out(mac + me + b"\x08\0" + h[:10] + struct.pack(">H", ck(h)) + h[12:] + struct.pack(">HHHH", sp, dp, 8 + len(d), 0) + d)
while True:
    f = s.recv(2000); mac = f[6:12]
    if f[12:14] == b"\x08\x06" and f[20:22] == b"\0\1" and f[38:42] == ip:
        out(mac + me + f[12:20] + b"\0\2" + me + ip + f[22:32])
    if f[12:14] != b"\x08\0" or f[23] != 17: continue
    src, sp, dp, d = f[26:30], *struct.unpack(">HH", f[34:38]), f[42:14 + int.from_bytes(f[16:18], "big")]
    if dp == 67:
        kind = d[d.index(b"\x35\x01", 240) + 2]; print("dhcp", kind, file=log)
        udp(b"\xff" * 6, b"\xff" * 4, 67, 68, b"\2" + d[1:16] + bytes([192, 168, 77, 50]) + d[20:240] + bytes([53, 1, 2 if kind == 1 else 5, 54, 4, *ip,
            1, 4, 255, 255, 255, 0, 3, 4, *ip, 6, 4, *ip, 51, 4, 0, 0, 14, 16, 255]))
    elif dp == 53:
        good = d[12:].startswith(b"\4time\4test\0"); print("name", ".".join(map(str, src)), good, file=log)
        udp(mac, src, 53, sp, d[:2] + (b"\x81\x80\0\1\0\2\0\0\0\0" + d[12:] + b"\xc0\x0c\0\5\0\1\0\0\0\x3c\0\2\xc0\x0c" + b"\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4" + ip
                                       if good else b"\x81\x83\0\1\0\0\0\0\0\0" + d[12:]))
    elif dp == 123:
        print("time", ".".join(map(str, src)), file=log)
        udp(mac, src, 123, sp, b"\x24\2\0\0".ljust(24, b"\0") + d[40:48] + b"\0" * 8 + struct.pack(">II", 1783188000 + 2208988800, 0))
