#!/usr/bin/env python3
"""tests/remote.py [CARD ...]: the remote link (arch/pc/net) with each network card QEMU has a driver of ours for:
DHCP, files both ways, log, screen, keyboard, a wrong key, the report on the disk. The disk starts itself, as a
real one does; "kernel" also tries a new kernel once, then the old one again, and a panic. X32=1: long mode. make test-remote."""
import os, re, socket, subprocess, sys, time, traceback
sys.path.insert(0, 'tools'); import remote as R
os.makedirs('build/test-remote', exist_ok=True)
x32 = os.environ.get('X32') == '1'; tag = 'x32' if x32 else 'i386'
elf = 'build/pc64/tos.elf' if x32 else 'build/pc/tos.elf'; KEY = '00112233445566778899aabbccddeeff'
env = dict(os.environ, MTOOLS_SKIP_CHECK='1')
def sh(*a): return subprocess.run(a, env=env, capture_output=True, text=True)
def port():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close(); return p
def run(card):
    kernel = card == 'kernel'; b = f'build/test-remote/{tag}-{card}'; img, log, bad = b + '.img', b + '.log', []
    sh('tests/mkdisk.sh', img, 'build/apps64' if x32 else 'build/apps'); sh('mdel', '-i', img + '@@1048576', '::SCRATCH.BIN')
    r = sh('python3', 'tools/mkboot.py', img, elf, f'report remote={KEY}' + (' tee' if card == 'pcnet' else ' gem mint' if card == 'e1000e' else ' gem')); bad += [r.stderr] if r.returncode else []
    p = port(); dev = {'kernel': 'e1000', 'ne2k_isa': 'ne2k_isa,iobase=0x300,irq=10'}.get(card, card)
    q = subprocess.Popen(['qemu-system-x86_64' if x32 else 'qemu-system-i386', '-m', '64', '-display', 'none', '-debugcon', 'file:' + log, '-rtc', 'base=localtime',
        '-drive', f'file={img},format=raw,if=ide', '-netdev', f'user,id=n,hostfwd=udp:127.0.0.1:{p}-:4068', '-device', dev + ',netdev=n'], stderr=subprocess.DEVNULL)
    def check(what, ok): bad.extend([] if ok else [what])
    def up(k, t=60):
        end = time.time() + t
        while True:
            try: return k.hello(1.5)
            except R.Dead:
                if time.time() > end: raise
    try:
        k = R.Link('127.0.0.1', bytes.fromhex(KEY), p); up(k)
        w = R.Link('127.0.0.1', bytes(16), p)
        try: w.hello(1); check('a wrong key was let in', False)
        except R.Dead: pass
        k.hello(); time.sleep(4)                                # the desktop or the shell is there
        data = os.urandom(100001); k.put('C:\\R.BIN', data); check('file', k.get('C:\\R.BIN') == data)
        rep = k.get('C:\\HWINFO.TXT').decode('latin-1'); check('the key is in the report', KEY not in rep); check('report', 'end of report' in rep and '== PCI ==' in rep and 'QEMU' in rep)
        n = k.job(2, 'C:\\*.*'); check('list', b'R.BIN' in k.call(R.UNSTAGE, 0, 0, 1024)[1])
        check('delete', k.job(3, 'C:\\R.BIN') == 0)
        at, d = k.call(R.LOG, 0); check('log', b'gem4x86' in d)
        check('peek', k.read(0xFFFF0, 16)[0] == 0xEA)
        check('poke of nothing', k.call(R.POKE, 0xF0000000, 4, 0, b'1234')[0] == 1)
        check('pci', k.call(R.PCIR, 0)[1][:2] == b'\x86\x80')
        ok, s = k.call(R.SCREEN); R.shot(k, b + '.png'); check('screen', ok)
        old = R.struct.unpack('<iiii', k.call(R.STATE)[1])[2]
        # upload blocks in any order, each only once
        k.seq += 3; hi = k.seq; k.send(hi, (R.STAGE, 0, 0, 0, b'new.')); k.send(hi - 1, (R.STAGE, 4, 0, 0, b'more')); time.sleep(.1)
        k.send(hi, (R.STAGE, 0, 0, 0, b'OLD!')); k.send(hi - 70, (R.STAGE, 0, 0, 0, b'OLD!')); time.sleep(.1); check('block order', k.call(R.UNSTAGE, 0, 0, 8)[1] == b'new.more')
        # a recorded command is no use a second time
        k.seq += 1; one = k.seq; k.send(one, (R.OUT, 0x80, 1, 0)); k.send(one - 3, (R.OUT, 0x80, 1, 0)); time.sleep(.1)
        if card == 'pcnet':                                     # in the shell: keys, then a file while it waits in GEMDOS
            for c in 'echo linked': k.key_(R.SET1[c])
            k.key_(0x1C); time.sleep(.5); check('keys', 'linked' in open(log, 'rb').read().decode('latin-1').split('echo linked')[-1])
        if kernel:
            new = open(elf, 'rb').read(); k.call(R.POKE, 0x600, 4, 0, b'1234')
            strip = b + '.elf'; sh('llvm-objcopy', '--strip-debug', elf, strip); new = bytearray(open(strip, 'rb').read())
            i = new.find(b'the remote link is open'); new[i:i + 10] = b'THE REMOTE'; ok = bytes(new)
            k.put('C:\\BOOT\\TOSNEW.ELF', ok); k.put(R.GRUBENV, R.env(try_new=1)); k.call(R.REBOOT); time.sleep(1); up(k); time.sleep(4)
            check('the new kernel', b'THE REMOTE' in b''.join(k.call(R.LOG, a)[1] for a in range(0, 16384, 1024)))
            k.call(R.REBOOT); time.sleep(1); up(k); time.sleep(4)
            check('the old one again', b'the remote link' in b''.join(k.call(R.LOG, a)[1] for a in range(0, 16384, 1024)))
            # the kernel breaks: it can still be asked why, and started again
            a = [l.split() for l in sh('nm', elf if not x32 else 'build/pc64/tos.x32.elf').stdout.splitlines() if l.endswith(' bios_tick')][0][0]
            k.call(R.POKE, int(a, 16), 1, 0, b'\x0f\x0b'); time.sleep(.5)
            check('the log after a panic', b'PANIC' in b''.join(k.call(R.LOG, a)[1] for a in range(0, 32768, 1024)))
            k.call(R.REBOOT); time.sleep(1); up(k); time.sleep(6)       # the report is on the disk
    except (R.Dead, SystemExit) as e: bad.append(f'{e}, test line {[f.lineno for f in traceback.extract_tb(e.__traceback__) if f.filename == __file__]}: ' + open(log, 'rb').read().decode('latin-1').replace('\r', '')[-300:].replace('\n', ' | '))
    finally: q.kill(); q.wait()
    if not bad:
        with open(img, 'rb') as f, open(b + '.p1', 'wb') as o: f.seek(1048576); o.write(f.read(65536 * 512))
        r = sh('fsck.fat', '-n', b + '.p1'); bad += [r.stdout[-300:]] if r.returncode else []
    print('FAIL' if bad else 'PASS', f'{tag}-remote-{card}', ' '.join(bad)); return bool(bad)
sys.exit(any([run(c) for c in (sys.argv[1:] or ['e1000', 'e1000e', 'i82559c', 'rtl8139', 'pcnet', 'ne2k_pci', 'ne2k_isa', 'kernel'])]))
