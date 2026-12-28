/*
 * XGEM - Copyright (C) 2026 Francis C Bullen
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.  It is distributed WITHOUT ANY WARRANTY; see
 * the file COPYING for details.
 */
/* blittest.c - host fuzz test: the software BLiTTER emulation (every raster op, all 16
 * logic ops, overlapping/backward copies, pattern fills) against a pixel-by-pixel
 * reference.  Build and run with "make hosttest". */
#include <string.h>
#include "vdi.h"
#include <stdio.h>
#include <stdlib.h>
HWINFO g_hw; SURFACE g_surf[XG_MAXWS]; volatile WORD g_split;
long Pgetpid(void){return 1;} long Syield(void){return 0;}
void *Mxalloc(long n,short m){return malloc(n);} void *Malloc(long n){return malloc(n);}
#define W 160
#define H 40
#define N (H*W/16*8)
static UWORD big[N*2+64*3], ref[N];
#define a (big+64)
#define b (big+N+128)
#undef sizeof_a

static int ST;   /* words per 16 pixels: = planes, or 2 for 1 plane in medium-res memory */
static int gp(UWORD*m,int P,int x,int y,int k){return (m[y*(W/16)*ST+(x>>4)*ST+k]>>(15-(x&15)))&1;}
static void sp(UWORD*m,int P,int x,int y,int k,int v){UWORD*w=&m[y*(W/16)*ST+(x>>4)*ST+k];UWORD bit=0x8000>>(x&15);if(v)*w|=bit;else *w&=~bit;}

int main(int argc,char**argv){int it,P=(argc>1?atoi(argv[1]):4),bad=0;BITMAP s,d;srand(5);ST=argc>2?atoi(argv[2]):P;
 for(it=0;it<20000;it++){int i,x,y,k,op=rand()%16,same=rand()%2;
  for(i=0;i<H*W/16*ST;i++){a[i]=rand();b[i]=rand();}
  int w=1+rand()%60,h=1+rand()%10,sx=rand()%(W-w),sy=rand()%(H-h),dx=rand()%(W-w),dy=rand()%(H-h);
  UWORD *dst= same? a:b;
  memcpy(ref,dst,(N*2));
  // reference: copy via temp of source
  static UWORD tmp[64][16][8];
  for(y=0;y<h;y++)for(x=0;x<w;x++)for(k=0;k<P;k++)tmp[x][y][k]=gp(a,P,sx+x,sy+y,k);
  for(y=0;y<h;y++)for(x=0;x<w;x++)for(k=0;k<P;k++){int S_=tmp[x][y][k],D=gp(ref,P,dx+x,dy+y,k),r;
    switch(op){case 0:r=0;break;case 1:r=S_&D;break;case 2:r=S_&!D;break;case 3:r=S_;break;case 4:r=!S_&D;break;case 5:r=D;break;case 6:r=S_^D;break;case 7:r=S_|D;break;case 8:r=!(S_|D);break;case 9:r=!(S_^D);break;case 10:r=!D;break;case 11:r=S_|!D;break;case 12:r=!S_;break;case 13:r=!S_|D;break;case 14:r=!(S_&D);break;default:r=1;}
    sp(ref,P,dx+x,dy+y,k,r);}
  s.base=a;s.w=W;s.h=H;s.planes=P;s.stride=ST;s.bpl=W/16*ST*2;s.interleave=1;s.plane_off=2;s.chunky=0;s.pen0=0; d=s; d.base=dst;
  rast_copy(&s,&d,sx,sy,dx,dy,w,h,op);
  if(memcmp(ref,dst,(N*2))){bad++; if(bad<5)printf("mismatch it=%d op=%d same=%d s=%d,%d d=%d,%d w=%d h=%d\n",it,op,same,sx,sy,dx,dy,w,h);}
 }
 printf("copy tests: %d failures of 20000\n",bad);
 // fill test
 bad=0;for(it=0;it<5000;it++){int i,x,y,k;for(i=0;i<H*W/16*ST;i++){a[i]=rand();}memcpy(ref,a,(N*2));
  int x1=rand()%W,x2=x1+rand()%(W-x1),y1=rand()%H,y2=y1+rand()%(H-y1),pix=rand()%(P==8?256:16),mode=1+rand()%4;UWORD pat[16];for(i=0;i<16;i++)pat[i]=rand();
  for(y=y1;y<=y2;y++)for(x=x1;x<=x2;x++){int pb=(pat[y&15]>>(15-(x&15)))&1;for(k=0;k<P;k++){int bit=(pix>>k)&1,D=gp(ref,P,x,y,k),r;
   switch(mode){case 2:r=bit?(pb|D):(!pb&D);break;case 3:r=pb^D;break;case 4:r=bit?(!pb|D):(pb&D);break;default:r=bit?pb:0;}
   sp(ref,P,x,y,k,r);}}
  s.base=a; rast_fill(&s,x1,y1,x2,y2,pix,pat,1,mode);
  if(memcmp(ref,a,(N*2))){bad++;if(bad<5)printf("fill mismatch %d %d-%d %d-%d mode %d pix %d\n",it,x1,x2,y1,y2,mode,pix);}}
 printf("fill tests: %d failures of 5000\n",bad);
 return 0;}
