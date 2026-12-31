"""NETTEST on the 64-bit kernel, which has no desktop yet: from the command line. PORT CARD (tests/net.sh x32)"""
import subprocess,time,socket,os,sys
D='build/test-net/x32/'; env=dict(os.environ,MTOOLS_SKIP_CHECK='1'); port=int(sys.argv[1]); nic=sys.argv[2]
subprocess.run(['tests/mkdisk.sh',D+'h.img','build/apps64'],check=True,stdout=subprocess.DEVNULL)
for f in ('NETTEST.PRG','NET.CFG'): subprocess.run(['mcopy','-o','-i',D+'h.img@@1048576',D+'prg/'+f,'::'],env=env,check=True)
if os.path.exists(D+'m.sock'): os.unlink(D+'m.sock')
q=subprocess.Popen(['qemu-system-x86_64','-m','128','-kernel','build/pc64/tos.elf','-append','tee net','-drive','file='+D+'h.img,format=raw,if=ide','-display','none','-debugcon','file:'+D+'c.txt','-monitor','unix:'+D+'m.sock,server,nowait','-netdev','user,id=n','-device',nic+',netdev=n'],stderr=subprocess.DEVNULL)
time.sleep(14); s=socket.socket(socket.AF_UNIX); s.connect(D+'m.sock'); time.sleep(.2)
for c in 'nettest': s.sendall(('sendkey %s\n'%c).encode()); time.sleep(.12)
s.sendall(b'sendkey ret\n'); time.sleep(45); q.kill(); q.wait()
subprocess.run(['mcopy','-o','-n','-i',D+'h.img@@1048576','::NET.LOG',D+'net.log'],env=env)
print(open(D+'c.txt',errors='replace').read().replace('\r','')[-300:])
