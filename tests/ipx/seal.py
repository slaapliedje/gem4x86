"""dos/seal.c against RFC 8439's example, Python's hashlib and the library cryptography (if it is there): seal.py PROGRAM"""
import hashlib, os, random, subprocess, sys
p = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True); bad = []
def ask(l): p.stdin.write(l + '\n'); p.stdin.flush(); return p.stdout.readline().strip()
k = bytes(range(0x80, 0xa0)); n = bytes.fromhex('070000004041424344454647'); a = bytes.fromhex('50515253c0c1c2c3c4c5c6c7')
t = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
r = ask(f'aead {k.hex()} {n.hex()} x{a.hex()} x{t.hex()}')
if not (r.startswith('d31a8d34648e60db7b86afbc53ef7ec2') and r.endswith('1ae10b594f09e26a7e902ecbd0600691 1')): bad.append('RFC 8439: ' + r)
R = random.Random(1)
for i in list(range(0, 130)) + [1000, 1424]:
    d = R.randbytes(i)
    if ask('sha ' + d.hex()) != hashlib.sha256(d).hexdigest(): bad.append(f'SHA-256 of {i} bytes')
try:
    from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305 as C
    for i in range(400):
        k, n, a, t = R.randbytes(32), R.randbytes(12), R.randbytes(R.randrange(40)), R.randbytes(R.randrange(1500))
        if i % 5 == 0: k = b'\xff' * 32; t = b'\xff' * len(t)
        if ask(f'aead {k.hex()} {n.hex()} x{a.hex()} x{t.hex()}') != C(k).encrypt(n, t, a).hex() + ' 1': bad.append(f'sealing, try {i}'); break
    who = 'cryptography'
except ImportError: who = 'RFC only'
for i in range(200):
    r = ask('invite ' + R.randbytes(14).hex()).split()
    if r[1:] != ['0', '0'] and not (r[1] == '0' and int(r[2]) <= 2): bad.append('invitation ' + ' '.join(r)); break
if ask('packets') != '1': bad.append('packets')
print('FAIL' if bad else 'PASS', f'sealed packets ({who})', '; '.join(bad)); sys.exit(bool(bad))
