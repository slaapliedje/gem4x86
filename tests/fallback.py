#!/usr/bin/env python3
"""tests/fallback.py: a kernel that never reaches the desktop: the next start takes C:\\BOOT\\TOSOLD.ELF, the one after
that tries the new one again. The disk starts itself, by the GRUB of tools/mkboot.py."""
import os, struct, subprocess, sys, time
D = 'build/test-fallback'; os.makedirs(D, exist_ok=True); img = D + '/d.img'; env = dict(os.environ, MTOOLS_SKIP_CHECK='1'); FS = img + '@@1048576'
def sh(*a): return subprocess.run(a, env=env, capture_output=True, text=True)
def start(secs=25, want=None):
    log = D + '/log'; open(log, 'w').close()
    q = subprocess.Popen(['qemu-system-i386', '-M', 'pc,accel=kvm', '-m', '64', '-display', 'none', '-debugcon', 'file:' + log, '-drive', f'file={img},format=raw,if=ide'], stderr=subprocess.DEVNULL)
    t = time.time(); s = ''
    while time.time() - t < secs and 'B4: ' not in s: time.sleep(.3); s = open(log, errors='replace').read()
    time.sleep(1); q.kill(); q.wait(); return s
def mark(): return [l for l in sh('mtype', '-i', FS, '::BOOT/GRUB/GRUBENV').stdout.splitlines() if l.startswith('booting')]
bad = []
def check(what, ok): bad.extend([] if ok else [what])
sh('tests/mkdisk.sh', img, 'build/apps'); r = sh('python3', 'tools/mkboot.py', img, 'build/pc/tos.elf', 'gem tee'); check('mkboot ' + r.stderr, not r.returncode)
s = start(); check('a good one starts', 'B4: ' in s); check('and takes the mark away', mark() == ['booting=0'])
sh('mcopy', '-o', '-i', FS, '::BOOT/TOS.ELF', D + '/good.elf'); e = bytearray(open(D + '/good.elf', 'rb').read()); i = e.find(b'B4: the desktop starts'); old = bytearray(e); old[i:i + 7] = b'B4: OLD'; open(D + '/old.elf', 'wb').write(old)
entry, ph, n = struct.unpack_from('<I', e, 24)[0], struct.unpack_from('<I', e, 28)[0], struct.unpack_from('<H', e, 44)[0]
for k in range(n):
    t, off, va, pa, fs = struct.unpack_from('<5I', e, ph + 32 * k)
    for base in (va, pa):
        if t == 1 and base <= entry < base + fs: e[off + entry - base:off + entry - base + 2] = b'\xeb\xfe'
open(D + '/broken.elf', 'wb').write(e); sh('mcopy', '-o', '-i', FS, D + '/broken.elf', '::BOOT/TOS.ELF')
s = start(6); check('a broken one starts', 'B4: ' not in s); check('its mark stays', mark() == ['booting=1'])
s = start(6); check('without an old one it is tried again', 'B4: ' not in s)
sh('mcopy', '-o', '-i', FS, D + '/old.elf', '::BOOT/TOSOLD.ELF')
s = start(); check('then the old one', 'B4: OLD' in s); check('once', mark() == ['booting=0'])
s = start(6); check('and the new one again', 'B4: ' not in s)
s = start(); check('and the old one again', 'B4: OLD' in s)
sh('mcopy', '-o', '-i', FS, D + '/good.elf', '::BOOT/TOS.ELF'); s = start(); check('a good one stays', 'B4: the' in s); s = start(); check('a good one stays, twice', 'B4: the' in s)
print('FAIL' if bad else 'PASS', 'fallback', '; '.join(bad)); sys.exit(bool(bad))
