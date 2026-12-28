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
/* Host-only stand-in for MiNTLib <osbind.h>: prototypes so the XGEM tree
 * can be syntax-checked with a native compiler.  Never used on target. */
#ifndef HOST_OSBIND_H
#define HOST_OSBIND_H
typedef struct { char d_reserved[21]; unsigned char d_attrib;
  unsigned short d_time, d_date; long d_length; char d_fname[14]; } _DTA;
typedef struct { void (*midivec)(void); void (*vkbderr)(void); void (*vmiderr)(void);
  void (*statvec)(void*); void (*mousevec)(void*); void (*clockvec)(void*);
  void (*joyvec)(void*); void (*midisys)(void); void (*ikbdsys)(void); } _KBDVECS;
typedef struct { long b_free, b_total, b_secsiz, b_clsiz; } _DISKINFO;
long Fopen(const char*,short); long Fclose(short); long Fread(short,long,void*);
long Fwrite(short,long,const void*); long Fcreate(const char*,short);
long Fseek(long,short,short); long Fsfirst(const char*,short); long Fsnext(void);
void Fsetdta(_DTA*); _DTA *Fgetdta(void); long Dgetdrv(void); long Dsetdrv(short);
long Dgetpath(char*,short); long Dsetpath(const char*); long Dfree(_DISKINFO*,short);
long Dcreate(const char*); long Ddelete(const char*); long Fdelete(const char*);
long Frename(short,const char*,const char*); long Fattrib(const char*,short,short);
void *Malloc(long); long Mfree(void*); void *Mxalloc(long,short); long Mshrink(void*,long);
long Pexec(short,const char*,const void*,const void*); void Pterm(short); void Pterm0(void);
void Ptermres(long,short); long Super(void*); long Supexec(long(*)(void));
void *Setexc(short,void*); _KBDVECS *Kbdvbase(void); long Kbshift(short);
long Bconin(short); long Bconstat(short); long Bconout(short,short);
short Getrez(void); void *Physbase(void); void *Logbase(void);
void Setscreen(void*,void*,short); short Setcolor(short,short);
short Blitmode(short); long Cconws(const char*); long Drvmap(void);
unsigned short Tgettime(void); unsigned short Tgetdate(void); void Vsync(void); void Initmous(short,void*,void*);
#endif
/* XBIOS used by XDesk's Format and Print Screen (macros in MiNTLib) */
short Flopfmt(void*,long,short,short,short,short,short,long,short);
short Flopwr(void*,long,short,short,short,short,short);
void Protobt(void*,long,short,short); void Scrdmp(void); long Random(void);
