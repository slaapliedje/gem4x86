#!/usr/bin/env python3
"""tests/hotplug.py [KIND ...]: a USB keyboard that is plugged in and unplugged while the system runs, on each kind of
controller and behind a hub; also the whole hub, a key held down while the keyboard goes, and ROUNDS (40) times in a
row, after which it must still work (nothing leaks). There is no PS/2 keyboard. make test-usb runs it."""
import subprocess,socket,time,sys,os
D='build/test-hotplug'; os.makedirs(D,exist_ok=True); bad=0; ROUNDS=int(os.environ.get('ROUNDS','40'))
C={'uhci':['piix3-usb-uhci,id=u'],'ohci':['pci-ohci,id=u'],'xhci':['qemu-xhci,id=u'],
   'ehci':['ich9-usb-ehci1,id=u,addr=1d.7,multifunction=on','ich9-usb-uhci1,masterbus=u.0,firstport=0,addr=1d.0,multifunction=on','ich9-usb-uhci2,masterbus=u.0,firstport=2,addr=1d.1','ich9-usb-uhci3,masterbus=u.0,firstport=4,addr=1d.2']}
def run(name):
    global bad
    kind,_,hub=name.partition('-'); img=f'{D}/{name}.img'; log=f'{D}/{name}.log'; sock=f'{D}/{name}.sock'
    subprocess.run(['tests/mkdisk.sh',img,'build/apps'],check=True)
    for f in ('TEST.BAT','HELLO.TXT','ACCTEST.ACC'): subprocess.run(['mdel','-i',img+'@@1048576','::'+f],env=dict(os.environ,MTOOLS_SKIP_CHECK='1'),stderr=subprocess.DEVNULL)
    if os.path.exists(sock): os.unlink(sock)
    open(log,'w').close()
    q=subprocess.Popen(['qemu-system-i386','-M','pc,i8042=off','-m','64','-kernel','build/pc/tos.elf','-append','tee fb=640x480x16','-drive',f'file={img},format=raw,if=ide','-display','none','-no-reboot','-debugcon','file:'+log,'-monitor',f'unix:{sock},server,nowait']+[a for d in C[kind] for a in ('-device',d)],stderr=subprocess.DEVNULL)
    con=lambda: open(log,'rb').read().decode('latin-1').replace('\r','')
    def until(f,t=12):
        e=time.time()+t
        while time.time()<e and q.poll() is None:
            if f(): return True
            time.sleep(.05)
        return bool(f())
    if not until(lambda:'Type help' in con(),40): print('FAIL hotplug',name,'no prompt'); bad+=1; q.kill(); q.wait(); return
    s=socket.socket(socket.AF_UNIX); s.connect(sock)
    def m(c,g=.05): s.sendall((c+'\n').encode()); time.sleep(g)
    where='bus=u.0,port=1.2' if hub else 'bus=u.0,port=1'
    found=lambda: con().count('usb: keyboard'); gone=lambda: con().count('unplugged')
    def plug(w=where):
        n=found(); m(f'device_add usb-kbd,id=k,{w}'); return until(lambda: found()>n)
    def pull(what='k'):
        n=gone(); m(f'device_del {what}'); return until(lambda: gone()>n)
    def types(word):
        for ch in f'echo {word}': m('sendkey '+('spc' if ch==' ' else ch)+' 40',.12)
        m('sendkey ret 40',.12); return until(lambda: con().count(word)>=2,4)
    def say(ok,what):
        global bad
        print('PASS' if ok else 'FAIL','hotplug',name,what,'' if ok else '| '+' | '.join(l for l in con().split('\n') if 'usb' in l or 'PANIC' in l or 'xcept' in l)[-400:]); bad+=not ok
    time.sleep(1)
    if hub: m('device_add usb-hub,id=h,bus=u.0,port=1'); time.sleep(3)
    say(plug() and types('first'),'comes while it runs, and types')
    # a held shift must not stay
    m('sendkey shift 4000'); ok=pull(); ok=ok and plug(); time.sleep(4.5)       # let go when there is a new keyboard already
    say(ok and types('again') and 'AGAIN' not in con(),'goes with a key held down, comes back')
    pull(); ok=True
    for i in range(ROUNDS): ok=ok and plug() and pull()
    say(ok and plug() and types('still'),f'{ROUNDS} times in a row')
    if hub and kind!='ehci':            # there QEMU 11.2 itself stops (usb_handle_packet: assertion) when the hub is pulled
        ok=pull('h') and until(lambda: con().count('unplugged')>=con().count('usb: keyboard'))
        m('device_add usb-hub,id=h,bus=u.0,port=1'); time.sleep(3)
        say(ok and plug() and types('whole'),'goes with the whole hub')
    m('quit'); q.wait()
for n in sys.argv[1:] or ['uhci','ohci','ehci','xhci','uhci-hub','ohci-hub','ehci-hub','xhci-hub']: run(n)
sys.exit(bad>0)
