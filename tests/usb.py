#!/usr/bin/env python3
"""tests/usb.py [KIND[-hub|-gem] ...]: a USB keyboard and mouse on each kind of controller (uhci, ohci,
ehci, xhci), on its ports or behind a hub, with no PS/2 controller in the machine. Types a command
at the shell; with -gem opens a menu with the mouse (build/test-usb/*.ppm). X32=1: the long-mode
kernel. make test-usb runs it."""
import subprocess,socket,time,sys,os
os.makedirs('build/test-usb',exist_ok=True)
tag='x32' if os.environ.get('X32')=='1' else 'i386'
bad=0
x32=os.environ.get('X32')=='1'
def run(name,devs,mach='pc,i8042=off',words='',gem=False):
    img=f'build/test-usb/{tag}-{name}.img'; log=f'build/test-usb/{tag}-{name}.log'; sock=f'build/test-usb/{tag}-{name}.sock'
    subprocess.run(['tests/mkdisk.sh',img,'build/apps64' if x32 else 'build/apps'],check=True)
    for f in ('TEST.BAT','HELLO.TXT','ACCTEST.ACC'): subprocess.run(['mdel','-i',img+'@@1048576','::'+f],env=dict(os.environ,MTOOLS_SKIP_CHECK='1'),stderr=subprocess.DEVNULL)
    if os.path.exists(sock): os.unlink(sock)
    open(log,'w').close()
    q=subprocess.Popen(['qemu-system-x86_64' if x32 else 'qemu-system-i386','-M',mach,'-m','64','-kernel','build/pc64/tos.elf' if x32 else 'build/pc/tos.elf','-append','tee fb=640x480x16 '+('gem ' if gem else '')+words,'-drive',f'file={img},format=raw,if=ide','-display','none','-no-reboot','-debugcon','file:'+log,'-monitor',f'unix:{sock},server,nowait']+[a for d in devs for a in ('-device',d)],stderr=subprocess.PIPE)
    def con(): return open(log,'rb').read().decode('latin-1').replace('\r','')
    t=time.time(); want='desktop starts' if gem else 'Type help'
    while want not in con() and time.time()-t<40 and q.poll() is None: time.sleep(.3)
    if q.poll() is not None: print(name,'QEMU:',q.stderr.read()[-300:]); return
    s=socket.socket(socket.AF_UNIX); s.connect(sock)
    def m(c,g=.06): s.sendall((c+'\n').encode()); time.sleep(g)
    time.sleep(1)
    if gem:
        time.sleep(2)
        for i in range(30): m('mouse_move -10 -10',.03)
        m('mouse_move 78 6'); m('mouse_move 1 1'); time.sleep(1.5); m(f'screendump build/test-usb/{tag}-{name}.ppm',.5)
    else:
        for ch in 'echo usb': m('sendkey '+('spc' if ch==' ' else ch))
        m('sendkey shift-w'); 
        for k in ('o','r','k','s','ret'): m('sendkey '+k)
        time.sleep(1)
    out=con(); m('quit'); q.wait()
    u=[l for l in out.split('\n') if l.startswith('usb') or 'PANIC' in l or 'EXCEPTION' in l or 'xhci' in l]
    global bad
    n=sum(' on ' in l and 'not started' not in l for l in u)
    if gem:     # the File menu is open: white below its title, and the title turned over
        p=open(f'build/test-usb/{tag}-{name}.ppm','rb').read(); px=lambda x,y: p[-640*480*3+(y*640+x)*3:][:3]
        ok=px(70,3)==b'\0\0\0' and px(70,30)==b'\xff\xff\xff'
    else: ok=out.count('usbWorks')>=2
    ok=ok and n==2
    print('PASS' if ok else 'FAIL',f'{tag}-usb-{name}','' if ok else '|'.join(u)); bad+=not ok
H='usb-hub,bus=u.0,port=1','usb-kbd,bus=u.0,port=1.1','usb-mouse,bus=u.0,port=1.2'
D='usb-kbd,bus=u.0','usb-mouse,bus=u.0'
C={'uhci':['piix3-usb-uhci,id=u'],'ohci':['pci-ohci,id=u'],'xhci':['qemu-xhci,id=u'],
   'ehci':['ich9-usb-ehci1,id=u,addr=1d.7,multifunction=on','ich9-usb-uhci1,masterbus=u.0,firstport=0,addr=1d.0,multifunction=on','ich9-usb-uhci2,masterbus=u.0,firstport=2,addr=1d.1','ich9-usb-uhci3,masterbus=u.0,firstport=4,addr=1d.2']}
for n in (sys.argv[1:] or ['uhci','uhci-hub','ohci','ohci-hub','ehci','ehci-hub','xhci','xhci-hub','uhci-gem','ohci-gem','ehci-gem','xhci-gem']):
    base,_,k=n.partition('-')
    run(n,C[base]+list(H if k=='hub' else D),gem=k=='gem')
sys.exit(bad>0)
