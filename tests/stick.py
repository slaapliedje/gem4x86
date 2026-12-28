#!/usr/bin/env python3
"""tests/stick.py [KIND ...]: gem4x86 started by the PC's BIOS from a USB stick on each kind of controller
(uhci, ohci, ehci, xhci, or -hub: behind a hub; QEMU has no USB 2 hub for ehci), with a SATA or IDE disk in the PC too. The stick must be C:,
the kernel's file system tests run on it, and mtools' and fsck.fat's view of it must agree afterwards.
"plain" is a stick without partitions, as D:. X32=1: the long-mode kernel. make test-stick runs it."""
import subprocess,time,sys,os,re
os.makedirs('build/test-stick',exist_ok=True)
x32=os.environ.get('X32')=='1'; tag='x32' if x32 else 'i386'
env=dict(os.environ,MTOOLS_SKIP_CHECK='1')
elf='build/pc64/tos.elf' if x32 else 'build/pc/tos.elf'; qemu='qemu-system-x86_64' if x32 else 'qemu-system-i386'
C={'uhci':['piix3-usb-uhci,id=u'],'ohci':['pci-ohci,id=u'],'ehci':['usb-ehci,id=u'],'xhci':['qemu-xhci,id=u']}
def sh(*a): return subprocess.run(a,env=env,capture_output=True,text=True)
def run(name):
    kind,_,how=name.partition('-'); plain=kind=='plain'
    b=f'build/test-stick/{tag}-{name}'; img=b+'.img'; log=b+'.log'; other=b+'-hd.img'; bad=[]
    sh('tests/mkdisk.sh',img,'build/apps64' if x32 else 'build/apps')
    if plain:
        fs=b+'.fs'; subprocess.run(['truncate','-s','300M',fs]); sh('mkfs.fat','-F','32',fs); sh('mcopy','-i',fs,'README.md','::HELLO.MD')
    else:
        r=sh('python3','tools/mkboot.py',img,elf,'test tee'); bad+=[r.stderr] if r.returncode else []
    subprocess.run(['cp',img,other]) if plain else sh('tests/mkdisk.sh',other,'build/apps64' if x32 else 'build/apps')
    open(log,'w').close()
    port=['usb-hub,bus=u.0,port=1'] if how=='hub' else []
    where='u.0,port=1.1' if how=='hub' else 'u.0'
    cmd=[qemu,'-m','64','-display','none','-no-reboot','-debugcon','file:'+log,'-rtc','base=localtime',
         '-device','isa-debug-exit,iobase=0xf4,iosize=0x04','-drive',f'file={other},format=raw,if=ide']
    for d in C['ehci' if plain else kind]+port: cmd+=['-device',d]
    cmd+=['-drive',f'file={fs if plain else img},format=raw,if=none,id=s','-device',f'usb-storage,drive=s,bus={where}'+('' if plain else ',bootindex=0')]
    if plain: cmd+=['-kernel',elf,'-append','tee test=0']
    t0=time.time(); q=subprocess.Popen(cmd,stderr=subprocess.PIPE)
    con=lambda: open(log,'rb').read().decode('latin-1').replace('\r','')
    want='Type help' if plain else 'B2: OK'
    while want not in con() and q.poll() is None and time.time()-t0<240 and 'PANIC' not in con() and 'FAIL' not in con(): time.sleep(.3)
    t=con(); time.sleep(.5)
    if q.poll() is None: q.kill()
    q.wait()
    if want not in t: bad.append('no "%s": %s'%(want,' | '.join(t.split('\n')[-4:])))
    if not re.search(r'usa: .* MB',t): bad.append('stick not found')
    if plain:
        if 'drive E: usa, no partitions' not in t: bad.append('not a drive')
    else:
        if 'drive C: usa' not in t: bad.append('the stick is not C:')
        # what TOS wrote, seen from outside
        with open(img,'rb') as f, open(b+'.p1','wb') as o: f.seek(1048576); o.write(f.read(65536*512))
        r=sh('fsck.fat','-n',b+'.p1'); bad+=[r.stdout[-200:]] if r.returncode else []
        if 'B2OUT' not in sh('mdir','-b','-i',b+'.p1','::').stdout: bad.append('nothing written')
    print('FAIL' if bad else 'PASS',f'{tag}-stick-{name}',f'{time.time()-t0:.0f} s','|'.join(bad)); return bool(bad)
sys.exit(any([run(n) for n in (sys.argv[1:] or ['uhci','ohci','ehci','xhci','uhci-hub','ohci-hub','xhci-hub','plain'])]))
