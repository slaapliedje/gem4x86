"""One side of a sealed IPX game (dos/ipx.c, dos/seal.c), by another hand: peer.py code IP PORT | host PORT CODE SECS | join IP PORT CODE SECS
It says "PY n" to everybody on socket 1234h (dos/test/ipxt.c), sends every packet twice, and false and open ones between."""
import hashlib, os, socket, struct, sys, time
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
SIGN = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789'
def write(ip, port, sec):
    b = socket.inet_aton(ip) + struct.pack('>H', port) + sec; b += hashlib.sha256(b).digest()[:1]; v = int.from_bytes(b, 'big')
    s = ''.join(SIGN[v >> 115 - 5 * i & 31] for i in range(24)); return '-'.join(s[i:i + 4] for i in range(0, 24, 4))
def read(s):
    v = 0
    for c in s.replace('-', ''): v = v << 5 | SIGN.index(c)
    b = v.to_bytes(15, 'big'); assert hashlib.sha256(b[:14]).digest()[0] == b[14]; return socket.inet_ntoa(b[:4]), struct.unpack('>H', b[4:6])[0], b[6:14]
if sys.argv[1] == 'code': print(write(sys.argv[2], int(sys.argv[3]), os.urandom(8))); sys.exit()
hosting = sys.argv[1] == 'host'; a = sys.argv[2:]; addr = None
if not hosting: addr = (a[0], int(a[1])); a = a[1:]
sec = read(a[1])[2]; secs = float(a[2]); me = os.urandom(8); n = 0; s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
if hosting: s.bind(('127.0.0.1', int(a[0])))
s.settimeout(.02); key = lambda i: ChaCha20Poly1305(hashlib.sha256(b'gem4x86 IPX one\0' + sec + i).digest())
def seal(p):
    global n
    n += 1; h = b'G4I1' + me + struct.pack('<Q', n); return h + key(me).encrypt(b'\0' * 4 + h[12:], p, h)
def unseal(d):
    if d[:4] != b'G4I1': return None
    try: return d[4:12], struct.unpack('<Q', d[12:20])[0], key(d[4:12]).decrypt(b'\0' * 4 + d[12:20], d[20:], d[:20])
    except Exception: return None
def ipx(to, tos, fr, frs, t=b''): return struct.pack('>HHBB4s6s2s4s6s2s', 0xFFFF, 30 + len(t), 0, 0, b'\0' * 4, to, tos, b'\0' * 4, fr, frs) + t
ALL = b'\xff' * 6; S = b'\x12\x34'; R = b'\0\2'; node = me[:6]; peers = {}; heard = {}; seen = set(); twice = 0; other = 0; plain = 0; k = 0; t0 = time.time(); last = 0; joined = hosting
while time.time() - t0 < secs:
    if time.time() - last > .16:
        last = time.time()
        if not joined: s.sendto(seal(ipx(b'\0' * 6, R, b'\0' * 6, R)), addr)
        else:
            k += 1; p = seal(ipx(ALL, S, node, S, b'PY %d' % k + b'\0' * 30)); bad = bytearray(p); bad[40] ^= 1
            for x in (list(peers.values()) if hosting else [addr]):
                for d in (bytes(bad), p, p, ipx(ALL, S, node, S, b'OPEN %d' % k + b'\0' * 30), p[:4] + os.urandom(8) + p[12:]): s.sendto(d, x)
    try: d, x = s.recvfrom(2048)
    except (TimeoutError, ConnectionRefusedError): continue
    plain += b'GEM' in d; u = unseal(d)
    if not u: other += 1; continue
    if u[:2] in seen: twice += 1; continue
    seen.add(u[:2]); p = u[2]
    if hosting and p[16:18] == R: peers[u[0]] = x; s.sendto(seal(ipx(u[0][:6], R, node, R)), x); continue
    if not hosting and p[16:18] == R: joined = True; node = p[10:16]; continue
    if p[16:18] == S: w = p[30:].split(b'\0')[0].split()[0].decode(); heard[w] = heard.get(w, 0) + 1
print('PY: node', node.hex(), 'sent', k, 'heard', heard, 'not understood', other, 'twice', twice, 'readable on the way', plain)
