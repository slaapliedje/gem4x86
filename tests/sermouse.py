#!/usr/bin/env python3
"""tests/sermouse.py: QEMU's Microsoft mouse on COM1 opens the desktop's menu and a click closes it. X32=1: long mode."""
import os, socket, subprocess, sys, time
from PIL import Image
x32 = os.environ.get('X32') == '1'; tag = 'x32' if x32 else 'i386'
os.makedirs('build/test-usb', exist_ok=True); b = f'build/test-usb/{tag}-sermouse'; sock = b + '.sock'
if os.path.exists(sock): os.unlink(sock)
subprocess.run(['tests/mkdisk.sh', b + '.img', 'build/apps64' if x32 else 'build/apps'], env=dict(os.environ, PLAIN='1'), stdout=subprocess.DEVNULL, check=True)
q = subprocess.Popen(['qemu-system-x86_64' if x32 else 'qemu-system-i386', '-kernel', 'build/pc64/tos.elf' if x32 else 'build/pc/tos.elf', '-append', 'gem fb=640x480x16',
    '-m', '64', '-display', 'none', '-drive', f'file={b}.img,format=raw', '-chardev', 'msmouse,id=m', '-serial', 'chardev:m', '-debugcon', f'file:{b}.log',
    '-monitor', f'unix:{sock},server,nowait'], stderr=subprocess.DEVNULL)
def log(): return open(b + '.log', 'rb').read() if os.path.exists(b + '.log') else b''
def menu(n):
    c(f'screendump {b}-{n}.ppm', 1); im = Image.open(f'{b}-{n}.ppm').convert('RGB')
    return im.getpixel((160, 40)) == (255, 255, 255)
try:
    end = time.time() + 60
    while b'the desktop starts' not in log() and time.time() < end: time.sleep(.3)
    time.sleep(8); s = socket.socket(socket.AF_UNIX); s.connect(sock)
    def c(x, gap=.1): s.sendall((x + '\n').encode()); time.sleep(gap)
    c('info mice', .5); m = [l for l in s.recv(9999).decode().splitlines() if 'Microsoft' in l]
    c('mouse_set ' + m[0].split('#')[1].split(':')[0])
    for x in ['-90 0'] * 8 + ['0 -90'] * 6: c('mouse_move ' + x)    # not across the menu's titles
    before = menu('a')
    for _ in range(5): c('mouse_move 9 1')
    time.sleep(.5); down = menu('b')
    c('mouse_move 0 90'); c('mouse_move 0 90'); c('mouse_button 1', .3); c('mouse_button 0', .7); after = menu('c')
finally: q.kill()
ok = b'a serial one on COM1' in log() and (before, down, after) == (False, True, False)
print('PASS' if ok else 'FAIL', f'{tag}-sermouse', '' if ok else (before, down, after)); sys.exit(not ok)
