# draws XGEM's three alert icons, 32x32 in the 16 standard colours, and writes src/alerticn.h
from PIL import Image, ImageDraw
N=32; K=8
pal={0:(255,255,255),1:(0,0,0),2:(255,0,0),6:(255,255,0),9:(119,119,119),10:(170,0,0),14:(170,170,0)}
def shape(pts, off=(0,0)):
    im=Image.new('L',(N*K,N*K),0); ImageDraw.Draw(im).polygon([((x+off[0])*K,(y+off[1])*K) for x,y in pts],fill=255)
    im=im.resize((N,N),Image.BOX); return [[im.getpixel((x,y))>=128 for x in range(N)] for y in range(N)]
def ink(g,m,c):
    for y in range(N):
        for x in range(N):
            if m[y][x]: g[y][x]=c
def bits(g,rows,x0,y0,c):
    for y,r in enumerate(rows):
        for x,ch in enumerate(r):
            if ch=='#': g[y0+y][x0+x]=c
def poly_inset(pts,d):              # towards the middle
    cx=sum(p[0] for p in pts)/len(pts); cy=sum(p[1] for p in pts)/len(pts)
    out=[]
    for x,y in pts:
        l=((x-cx)**2+(y-cy)**2)**.5; out.append((x-(x-cx)*d/l,y-(y-cy)*d/l))
    return out
def new(): return [[-1]*N for _ in range(N)]
def sign(pts,layers):               # layers: how far in, which colour
    g=new()
    for d,c in layers: ink(g,shape(poly_inset(pts,d)),c)
    return g
BANG=['.####.','######','######','######','######','######','######','.####.','.####.','.####.','..##..','......','......','.####.','######','######','.####.']
QM=['..######..','.########.','####..####','###....###','.......###','......####','....#####.','...####...','...###....','...###....','..........','...###....','..#####...','...###....']
g1=sign([(16,0),(32,16),(16,32),(0,16)],[(0,1),(2,6)]); bits(g1,BANG,13,8,1)
g2=sign([(1.5,1),(30.5,1),(32,3.5),(17.5,32),(14.5,32),(0,3.5)],[(0,1),(2.2,6)]); bits(g2,QM,11,5,1)
o=9.4; g3=sign([(o,0),(32-o,0),(32,o),(32,32-o),(32-o,32),(o,32),(0,32-o),(0,o)],[(0,1),(1.2,0),(2.9,2)])
L={'S':['.####','##...','##...','.###.','...##','...##','...##','####.'],'T':['####','.##.','.##.','.##.','.##.','.##.','.##.','.##.'],
   'O':['.###.','##.##','##.##','##.##','##.##','##.##','##.##','.###.'],'P':['####.','##.##','##.##','##.##','####.','##...','##...','##...']}
x=5
for ch in 'STOP': bits(g3,L[ch],x,12,0); x+=len(L[ch][0])+1
out=['/* alerticn.h - the alerts\' icons: note, wait and stop, 32 x 32 in the 16 standard colours.\n * Drawn for XGEM by tools/alerticn.py; the planes one after the other, as in a resource. */']
for name,g in (('note',g1),('wait',g2),('stop',g3)):
    data=[]
    for p in range(4):
        for y in range(N):
            for w in range(2):
                v=0
                for b in range(16):
                    c=g[y][w*16+b]
                    if c>=0 and c>>p&1: v|=0x8000>>b
                data.append(v)
    mask=[sum(0x8000>>b for b in range(16) if g[y][w*16+b]>=0) for y in range(N) for w in range(2)]
    for kind,d in (('col',data),('mask',mask)):
        out.append('static const UWORD al_%s_%s[%d] = {'%(name,kind,len(d)))
        for i in range(0,len(d),12): out.append('    '+' '.join('0x%04X,'%v for v in d[i:i+12]))
        out.append('};')
import os,sys
open(os.path.join(os.path.dirname(os.path.abspath(sys.argv[0])),'..','src','alerticn.h') if len(sys.argv)<2 else sys.argv[1],'w').write('\n'.join(out)+'\n')
if len(sys.argv)>2:
    im=Image.new('RGB',(3*N+16,N+8),(187,187,187))
    for k,g in enumerate((g1,g2,g3)):
        for y in range(N):
            for x in range(N):
                if g[y][x]>=0: im.putpixel((4+k*(N+4)+x,4+y),pal[g[y][x]])
    im.resize((im.width*8,im.height*8),Image.NEAREST).save(sys.argv[2])
