#!/usr/bin/env python3
"""tests/sound.py [CARD ...]: runs SNDTEST.PRG on each sound card QEMU has (hda, ac97, es1370, sb16),
records what the card plays and measures the tones: pitch, side, level, length, and no holes
(build/test-sound/*.wav). X32=1: the long-mode kernel. M68K=1: the 68000 build, on the 68k layer."""
import subprocess,socket,time,sys,os
import numpy as np
os.makedirs('build/test-sound',exist_ok=True)
x32=os.environ.get('X32')=='1'; m68=os.environ.get('M68K')=='1'
tag=('x32' if x32 else 'i386')+('-68k' if m68 else '')
CARDS={'hda':['intel-hda','hda-output,audiodev=a'],'ac97':['AC97,audiodev=a'],'es1370':['ES1370,audiodev=a'],'sb16':['sb16,audiodev=a']}
#       left Hz, right Hz (0 silent), seconds
WANT=[(440,440,.56),(1000,1500,1.5),(700,700,.5),(0,2000,.5)]
def segments(a,rate):
    w=rate//100; n=len(a)//w; loud=np.abs(a[:n*w]).reshape(n,-1).max(1)>300
    out=[];s=None;gap=0
    for i,l in enumerate(list(loud)+[False]*12):
        if l:
            if s is None: s=i
            e=i;gap=0
        elif s is not None:
            gap+=1
            if gap>8: out.append((s*w,(e+1)*w)); s=None
    return out
def pitch(x,rate):
    if np.abs(x).max()<300: return 0,0,0
    f=np.abs(np.fft.rfft((x-x.mean())*np.hanning(len(x)))); k=int(f.argmax())
    e=f**2; band=e[max(0,k-6):k+7].sum()/e.sum()
    return k*rate/len(x),np.sqrt((x.astype(float)**2).mean()),band
def run(card):
    b=f'build/test-sound/{tag}-{card}'; img,log,sock,wav=b+'.img',b+'.log',b+'.sock',b+'.wav'
    subprocess.run(['tests/mkdisk.sh',img,'build/apps64' if x32 else 'build/apps'],check=True)
    env=dict(os.environ,MTOOLS_SKIP_CHECK='1')
    for f in ('TEST.BAT','HELLO.TXT','ACCTEST.ACC'): subprocess.run(['mdel','-i',img+'@@1048576','::'+f],env=env,stderr=subprocess.DEVNULL)
    prg='build/m68k/test/SND68K.PRG' if m68 else f'build/apps{"64" if x32 else ""}/SNDTEST.PRG'
    subprocess.run(['mcopy','-o','-i',img+'@@1048576',prg,'::SNDTEST.PRG'],env=env,check=True)
    for f in (sock,wav):
        if os.path.exists(f): os.unlink(f)
    open(log,'w').close()
    q=subprocess.Popen(['qemu-system-x86_64' if x32 else 'qemu-system-i386','-m','64','-kernel','build/pc64/tos.elf' if x32 else 'build/pc/tos.elf','-append','tee fb=640x480x8','-drive',f'file={img},format=raw,if=ide','-display','none','-no-reboot','-debugcon','file:'+log,'-audiodev',f'wav,id=a,path={wav},out.frequency=48000','-monitor',f'unix:{sock},server,nowait']+[x for d in CARDS[card] for x in ('-device',d)],stderr=subprocess.PIPE)
    con=lambda: open(log,'rb').read().decode('latin-1').replace('\r','')
    def until(t,s):
        e=time.time()+s
        while t not in con() and time.time()<e and q.poll() is None: time.sleep(.2)
        return t in con()
    bad=[]
    if not until('Type help',40): bad.append('no shell')
    else:
        s=socket.socket(socket.AF_UNIX); s.connect(sock); time.sleep(1)
        def key(k): s.sendall(f'sendkey {k}\n'.encode()); time.sleep(.08)
        for ch in 'sndtest': key(ch)
        time.sleep(.6); key('ret')
        if not until('SND END',60): bad.append('no end')
        time.sleep(.5)
    try: s.sendall(b'quit\n')
    except (NameError,OSError): q.terminate()
    try: q.wait(5)
    except subprocess.TimeoutExpired: q.kill()
    t=con(); bad+=[l for l in t.split('\n') if 'PANIC' in l or 'EXCEPTION' in l or l.startswith('SND') and 'wrong' in l]
    if 'SND lock 1 -129 0 -128' not in t: bad.append('lock')
    if os.path.exists(wav) and os.path.getsize(wav)>44 and open(wav,'rb').read(4)==b'RIFF':
        rate=48000; a=np.frombuffer(open(wav,'rb').read()[44:],'<i2'); a=a[:len(a)//2*2].reshape(-1,2).astype(int)
        seg=[x for x in segments(a,rate) if x[1]-x[0]>rate//5]
        got=[]
        for s0,e0 in seg:
            m=(e0-s0)//10; p=[pitch(a[s0+m:e0-m,c],rate) for c in (0,1)]
            got.append((p[0],p[1],(e0-s0)/rate))
        got=got[-len(WANT)-1:]              # the keys' clicks come first, the bell last
        show=' '.join(f'{l[0]:.0f}/{r[0]:.0f}Hz,{l[1]:.0f}/{r[1]:.0f},{d:.2f}s,{min(x[2] for x in (l,r) if x[0]):.3f}' for l,r,d in got)
        if len(got)<len(WANT)+1: bad.append('tones missing')
        for (wl,wr,wd),(l,r,d) in zip(WANT,got):
            for h,g in ((wl,l),(wr,r)):
                if abs(g[0]-h)>max(3,h*.004): bad.append(f'{g[0]:.0f} Hz for {h}')
                if h and g[2]<(.8 if h==440 else .99): bad.append(f'{h} Hz not clean: {g[2]:.3f}')
            if abs(d-wd)>.08: bad.append(f'{d:.2f} s for {wd}')
        if got and not (abs(got[-1][0][0]-2193)<20 and got[-1][2]<.4): bad.append('bell')
        if len(got)>2 and not .4<got[2][0][1]/max(1,got[2][1][1])<.6: bad.append('attenuation')
        print('    ',show)
    else: bad.append('no sound recorded')
    print('FAIL' if bad else 'PASS',f'{tag}-sound-{card}','|'.join(bad))
    return bool(bad)
sys.exit(any([run(c) for c in (sys.argv[1:] or CARDS)]))
