/*
 * Memory beyond the megabyte, for real-mode programs: XMS 2 (HIMEM.SYS) and
 * EMS 4.0 (EMM386), out of TOS's. An EMS page that is mapped appears in the
 * page frame at D000 by the page tables (X_VMEMS); a game does that thousands of times a second.
 */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include "rundos.h"
#ifdef __arm__
#include "cpu86.h"
#endif

#define KEEP (2 * 1024 * 1024L)         /* left for TOS */

/* TOS's memory. How much there is takes long to find out, on a PC with much of it, and extenders ask thousands of times. */
static struct { long most; u32 at; int known; } room;
long mem_most(void)                     /* the largest piece */
{
	if (!room.known || hz200() - room.at > 200) {
		room.most = Mxalloc(-1L, 3);
		room.at = hz200();
		room.known = 1;
	}
	return room.most;
}
long mem_take(long n)
{
	room.known = 0;
	return Mxalloc(n, 3);
}
void mem_give(void *p)
{
	room.known = 0;
	(void)Mfree(p);
}

static u32 avail(void)
{
	long n = mem_most();
	return n > KEEP ? (u32)(n - KEEP) & ~0xFFFFu : 0;
}

/* ---- XMS ------------------------------------------------------------------------- */

static struct { u8 *at; u32 kb; int used, locks; } xh[64];
static int a20;

static u8 *xms_place(u32 h, u32 off, u32 len)   /* a block's bytes, or real memory at seg:off */
{
	if (!h) {
		u32 a = LIN(off >> 16, off);
		return a + len <= 0x100000 ? mem + a : NULL;
	}
	if (h > 64 || !xh[h - 1].used || off > xh[h - 1].kb * 1024 || len > xh[h - 1].kb * 1024 - off)
		return NULL;
	return xh[h - 1].at + off;
}

void xms_service(void)                  /* the far call INT 2Fh, 4310h gives out */
{
	u32 h = DX, e = 0, n;
	int i;
	switch (AH) {
	case 0x00: SETAX(0x0200); SET16(cpu.ebx, 0x0200); SET16(cpu.edx, 0); return;
	case 0x01: case 0x02: e = 0x90; break;          /* no high memory area */
	case 0x03: case 0x05: a20 = 1; break;           /* as far as the program can tell */
	case 0x04: case 0x06: a20 = 0; break;
	case 0x07: SETAX(a20); SETL(cpu.ebx, 0); return;
	case 0x08:
		n = dpmi_small() ? 0 : avail() / 1024;  /* (dpmi.c: gap16) */
		if (n > 32 * 1024) n = 32 * 1024;       /* more confuses some */
		SETAX(n);
		SET16(cpu.edx, n);
		SETL(cpu.ebx, n ? 0 : 0xA0);
		return;
	case 0x09:
		for (i = 0; i < 64 && xh[i].used; i++)
			;
		if (i == 64) { e = 0xA1; break; }
		if (h * 1024 > avail() || dpmi_small()) { e = 0xA0; break; }
		xh[i].at = h ? (u8 *)mem_take((long)h * 1024) : NULL;
		if (h && !xh[i].at) { e = 0xA0; break; }
		xh[i].kb = h;
		xh[i].used = 1;
		xh[i].locks = 0;
		SET16(cpu.edx, i + 1);
		break;
	case 0x0A:
		if (h < 1 || h > 64 || !xh[h - 1].used) { e = 0xA2; break; }
		if (xh[h - 1].locks) { e = 0xAB; break; }
		if (xh[h - 1].at) mem_give(xh[h - 1].at);
		xh[h - 1].used = 0;
		break;
	case 0x0B: {
		u32 p = LIN(cpu.ds, SI), len = M32(p);
		u8 *from = xms_place(M16(p + 4), M32(p + 6), len), *to = xms_place(M16(p + 10), M32(p + 12), len);
		if (!from) e = 0xA3;
		else if (!to) e = 0xA5;
		else memmove(to, from, len);
		break;
	}
	case 0x0C:
		if (h < 1 || h > 64 || !xh[h - 1].used) { e = 0xA2; break; }
		xh[h - 1].locks++;
		SET16(cpu.edx, (u32)xh[h - 1].at >> 16);
		SET16(cpu.ebx, (u32)xh[h - 1].at);
		SETAX(1);
		return;
	case 0x0D:
		if (h < 1 || h > 64 || !xh[h - 1].used) { e = 0xA2; break; }
		if (!xh[h - 1].locks) { e = 0xAA; break; }
		xh[h - 1].locks--;
		break;
	case 0x0E:
		if (h < 1 || h > 64 || !xh[h - 1].used) { e = 0xA2; break; }
		for (n = 0, i = 0; i < 64; i++)
			n += !xh[i].used;
		SET16(cpu.edx, xh[h - 1].kb);
		SET16(cpu.ebx, (u32)xh[h - 1].locks << 8 | n);
		SETAX(1);
		return;
	case 0x0F: {
		u32 kb = BX;
		if (h < 1 || h > 64 || !xh[h - 1].used) { e = 0xA2; break; }
		if (xh[h - 1].locks) { e = 0xAB; break; }
		u8 *m = kb ? (u8 *)mem_take((long)kb * 1024) : NULL;
		if (kb && !m) { e = 0xA0; break; }
		if (m && xh[h - 1].at) memcpy(m, xh[h - 1].at, (kb < xh[h - 1].kb ? kb : xh[h - 1].kb) * 1024);
		if (xh[h - 1].at) mem_give(xh[h - 1].at);
		xh[h - 1].at = m;
		xh[h - 1].kb = kb;
		break;
	}
	case 0x10: SET16(cpu.edx, 0); e = 0xB1; break;  /* no upper memory blocks */
	case 0x11: e = 0xB2; break;
	default: e = 0x80; break;
	}
	SETAX(e == 0);
	if (e)
		SETL(cpu.ebx, e);
}

/* ---- EMS ----------------------------------------------------------------------------- */

#define FRAME 0xD000u
#define EP 16384u
#define NEH 64

static struct { u8 *at; void *block; u32 pages; int used, saved; char name[8]; u32 keep[4]; } eh[NEH];
static u32 map[4];                      /* handle << 16 | page, plus 1 << 31; 0: nothing */
static u32 emax;

static u8 *epage(u32 m) { return m ? eh[m >> 16 & 0x7FFF].at + (m & 0xFFFF) * EP : NULL; }

static void frame(void)                 /* the processor's page table does it: nothing is copied */
{
	unsigned long at[4];
	for (int p = 0; p < 4; p++) at[p] = (unsigned long)epage(map[p]);
#ifdef __arm__
	cpu86_ems((unsigned int)(mem + FRAME * 16), (const unsigned int *)at);
#else
	(void)__x86_trap14((long)X_VMEMS, (long)(mem + FRAME * 16), (long)at);
#endif
}

static void put(int p, u32 m)
{
	if (map[p] == m)
		return;
	map[p] = m;
	frame();
}

/* whole pages of the processor's, for that */
static void *pages(u8 **at, u32 n)
{
	void *b = n ? (void *)mem_take((long)(n * EP + 4095)) : NULL;
	*at = b ? (u8 *)(((unsigned long)b + 4095) & ~4095ul) : NULL;
	return b;
}

static u32 efree(void)
{
	u32 used = 0, n = avail() > 8192 ? (avail() - 8192) / EP : 0;
	for (int i = 0; i < NEH; i++)
		used += eh[i].used ? eh[i].pages : 0;
	if (!emax)
		emax = n + used > 512 ? 512 : n + used;         /* 8 MB */
	n = n < emax - used ? n : emax - used;
	return n;
}

static int hok(u32 h) { return h < NEH && eh[h].used; }

static u32 one(u32 phys, u32 log, u32 h)
{
	if (!hok(h)) return 0x83;
	if (phys >= 4) return 0x8B;
	if (log == 0xFFFF) { put((int)phys, 0); return 0; }
	if (log >= eh[h].pages) return 0x8A;
	put((int)phys, 1u << 31 | h << 16 | log);
	return 0;
}

static u32 ealloc(u32 n)                /* a handle, or -error */
{
	int i;
	for (i = 1; i < NEH && eh[i].used; i++)
		;
	if (i == NEH) return (u32)-0x85;
	if (n > efree()) return (u32)-0x88;
	eh[i].block = pages(&eh[i].at, n);
	if (n && !eh[i].at) return (u32)-0x88;
	eh[i].pages = n;
	eh[i].used = 1;
	eh[i].saved = 0;
	memset(eh[i].name, 0, 8);
	return (u32)i;
}

static u8 *eplace(u32 type, u32 h, u32 off, u32 page, u32 len)
{
	if (!type) {
		u32 a = LIN(page, off);
		return a + len <= 0x100000 ? mem + a : NULL;
	}
	if (!hok(h) || page * EP + off + len > eh[h].pages * EP) return NULL;
	return eh[h].at + page * EP + off;
}

int ems_service(void)
{
	u32 e = 0, h = DX, n;
	if (!snd_there() && 0)
		return DONE;
	switch (AH) {
	case 0x40: break;
	case 0x41: SET16(cpu.ebx, FRAME); break;
	case 0x42: SET16(cpu.ebx, efree()); SET16(cpu.edx, emax); break;
	case 0x43: case 0x5A:
		n = ealloc(BX);
		if ((int)n < 0) e = -n;
		else SET16(cpu.edx, n);
		break;
	case 0x44: e = one(AL, BX, h); break;
	case 0x45:
		if (!hok(h)) { e = 0x83; break; }
		if (eh[h].saved) { e = 0x86; break; }
		for (int p = 0; p < 4; p++)
			if (map[p] && (map[p] >> 16 & 0x7FFF) == h)
				map[p] = 0;
		frame();
		if (eh[h].at) mem_give(eh[h].block);
		eh[h].used = 0;
		break;
	case 0x46: SETAL(0x40); break;
	case 0x47:
		if (!hok(h)) { e = 0x83; break; }
		if (eh[h].saved) { e = 0x8D; break; }
		memcpy(eh[h].keep, map, sizeof map);
		eh[h].saved = 1;
		break;
	case 0x48:
		if (!hok(h)) { e = 0x83; break; }
		if (!eh[h].saved) { e = 0x8E; break; }
		for (int p = 0; p < 4; p++)
			put(p, eh[h].keep[p]);
		eh[h].saved = 0;
		break;
	case 0x4B:
		for (n = 0, h = 0; h < NEH; h++)
			n += (u32)eh[h].used;
		SET16(cpu.ebx, n);
		break;
	case 0x4C:
		if (!hok(h)) { e = 0x83; break; }
		SET16(cpu.ebx, eh[h].pages);
		break;
	case 0x4D: {
		u32 a = LIN(cpu.es, DI);
		for (n = 0, h = 0; h < NEH; h++)
			if (eh[h].used) {
				M16(a) = (u16)h;
				M16(a + 2) = (u16)eh[h].pages;
				a += 4;
				n++;
			}
		SET16(cpu.ebx, n);
		break;
	}
	case 0x4E: {
		u32 now[4];
		memcpy(now, map, sizeof now);
		if (AL == 3) { SETAL(16); break; }
		if (AL == 0 || AL == 2) memcpy(PTR(cpu.es, DI), now, 16);
		if (AL == 1 || AL == 2) {
			u32 m[4];
			memcpy(m, PTR(cpu.ds, SI), 16);
			for (int p = 0; p < 4; p++)
				put(p, m[p] && hok(m[p] >> 16 & 0x7FFF) ? m[p] : 0);
		}
		break;
	}
	case 0x50: {
		u32 a = LIN(cpu.ds, SI);
		for (n = CX; n-- && !e; a += 4) {
			u32 p = M16(a + 2);
			if (AL == 1) p = (p - FRAME) / 0x400;
			e = one(p, M16(a), h);
		}
		break;
	}
	case 0x51: {
		if (!hok(h)) { e = 0x83; break; }
		n = BX;
		u8 *m;
		void *b = pages(&m, n), *old = eh[h].block;
		if (n && !m) { e = 0x88; break; }
		if (m && eh[h].at) memcpy(m, eh[h].at, (n < eh[h].pages ? n : eh[h].pages) * EP);
		eh[h].at = m;
		eh[h].block = b;
		eh[h].pages = n;
		for (int p = 0; p < 4; p++)
			if (map[p] && (map[p] >> 16 & 0x7FFF) == h && (map[p] & 0xFFFF) >= n)
				map[p] = 0;
		frame();
		if (old) mem_give(old);
		break;
	}
	case 0x53:
		if (!hok(h)) { e = 0x83; break; }
		if (!AL) memcpy(PTR(cpu.es, DI), eh[h].name, 8);
		else memcpy(eh[h].name, PTR(cpu.ds, SI), 8);
		break;
	case 0x54: {
		if (AL == 1) {
			for (h = 0; h < NEH && !(eh[h].used && !memcmp(eh[h].name, PTR(cpu.ds, SI), 8)); h++)
				;
			if (h == NEH) e = 0xA0;
			else SET16(cpu.edx, h);
		} else if (AL == 2)
			SET16(cpu.ebx, NEH);
		else
			e = 0x8F;
		break;
	}
	case 0x57: {
		u32 a = LIN(cpu.ds, SI), len = M32(a);
		u8 *from = eplace(M8(a + 4), M16(a + 5), M16(a + 7), M16(a + 9), len);
		u8 *to = eplace(M8(a + 11), M16(a + 12), M16(a + 14), M16(a + 16), len);
		if (!from || !to) { e = 0x8A; break; }
		if (AL == 0)
			memmove(to, from, len);
		else
			for (n = 0; n < len; n++) {
				u8 t = to[n];
				to[n] = from[n];
				from[n] = t;
			}
		break;
	}
	case 0x58:
		if (!AL)
			for (n = 0; n < 4; n++) {
				M16(LIN(cpu.es, DI + 4 * n)) = (u16)(FRAME + n * 0x400);
				M16(LIN(cpu.es, DI + 4 * n + 2)) = (u16)n;
			}
		SET16(cpu.ecx, 4);
		break;
	case 0x59:
		if (AL == 1) { SET16(cpu.ebx, efree()); SET16(cpu.edx, emax); break; }
		M16(LIN(cpu.es, DI)) = 1024;
		M16(LIN(cpu.es, DI + 2)) = 0;
		M16(LIN(cpu.es, DI + 4)) = 16;
		M16(LIN(cpu.es, DI + 6)) = 0;
		M16(LIN(cpu.es, DI + 8)) = 0;
		break;
	default: e = 0x84; break;
	}
	SETH(cpu.eax, e);
	return DONE;
}

void mem_init(void)
{
	eh[0].used = 1;                                 /* the system's handle */
	memcpy(mem + ROM * 16 + 0x0A, "EMMXXXX0", 8);   /* where INT 67h's segment is looked at */
	M8(ROM * 16 + STUBS + 4 * 0xF3 + 1) = 0xCB;     /* the XMS entry: hlt, retf */
}
