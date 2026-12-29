/*
 * An ST's memory. A 68000 has 24 address lines: programs keep something of their own in an address's top byte
 * (GFA-BASIC does), and count on the shifter's three bytes for the screen. So a program has one large block that it
 * sees below 16 MB, at the addresses the kernel leaves out for such cases (X_VMAP, tos/vm86.h), and everything it
 * gets from Malloc is in there. The rest of this runner sees it at the same place; other programs (the AES draws in a
 * process of its own) know it by where it really is: really_at().
 */
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include "../include/tos/vm86.h"
#include "run68k.h"

u32 ar_lo, ar_hi;                       /* 0: there is none, memory is GEMDOS's */
static u32 really;

static struct piece { u32 at, size; int used; u32 owner; } *piece;        /* in order, without gaps */
static int npiece, cap;

int arena_init(void)
{
#ifdef __i386__
	static const u32 sizes[] = { 0xB00000, 0x400000 };      /* to 15 MB; to 8 MB */
	long most = (long)Malloc(-1L);
	for (unsigned i = 0; i < 2; i++) {
		if (most < (long)(sizes[i] + sizes[i] / 2))
			continue;
		long p = Mxalloc((long)sizes[i] + 4096, 3);
		if (p <= 0)
			continue;
		u32 at = ((u32)p + 4095) & ~4095u;
		if (__x86_trap14((long)X_VMAP, (long)VWIN, (long)at, (long)sizes[i]) < 0) {
			(void)Mfree((void *)p);
			continue;
		}
		cap = 128;
		if (!(piece = malloc((size_t)cap * sizeof *piece)))
			return 0;
		piece[0] = (struct piece){ VWIN, sizes[i], 0, 0 };
		npiece = 1;
		really = at;
		ar_lo = VWIN;
		ar_hi = VWIN + sizes[i];
		return 1;
	}
#endif
	return 0;
}

const void *really_at(u32 a)
{
	return (const void *)(a >= ar_lo && a < ar_hi ? a - ar_lo + really : a);
}

/* What malloc gave the runner, in a few ranges: programs see some of it (converted fonts, for one). */
#undef malloc
#undef calloc
#undef realloc
static struct { u32 lo, hi; } own[16];
static int nown;
static void *note(void *p, size_t n)
{
	u32 a = (u32)p, e = a + (u32)n;
	int i;
	if (!p)
		return p;
	for (i = 0; i < nown; i++)
		if (e + 0x10000 >= own[i].lo && a <= own[i].hi + 0x10000)
			break;
	if (i == nown) {
		if (nown < 16)
			own[nown].lo = a, own[nown++].hi = e;
		else
			i = 15;
	}
	if (a < own[i].lo)
		own[i].lo = a;
	if (e > own[i].hi)
		own[i].hi = e;
	return p;
}
void *own_malloc(size_t n) { return note(malloc(n), n); }
void *own_calloc(size_t k, size_t n) { return note(calloc(k, n), k * n); }
void *own_realloc(void *p, size_t n) { return note(realloc(p, n), n); }

/* An address with something in its top byte that isn't ours */
u32 untag(u32 a)
{
	u32 b = a & 0xFFFFFF;
	if (a < 0x1000000 || !ar_lo || !((b >= 0xFF8000 && a < 0xFF000000 && low_size > LOWMIN) || (b >= ar_lo && b < ar_hi) || (low_size > LOWMIN && b >= 0x800 && b < low_size)) || (low_size > LOWMIN && a - (u32)low < low_size) || (a >= (u32)_base->p_lowtpa && a < (u32)_base->p_hitpa)
	    || (a >= really && a < really + (ar_hi - ar_lo)))
		return a;
	for (int i = 0; i < nown; i++)
		if (a >= own[i].lo && a < own[i].hi)
			return a;
	return b;
}

/* The first megabyte of an ST is the PC's own here, with the drivers' buffers. Games write to addresses there without
 * asking, so a program with an ST's screen has one of its own, which slow_read and slow_write find. */
void low_grow(void)
{
	if (!ar_lo || low_size > LOWMIN)
		return;
	long p = Mxalloc((long)LOWTOP, 3);
	if (p <= 0)
		return;
	memset((void *)p, 0, LOWTOP);
	memcpy((void *)p, low, LOWMIN);
	low = (u8 *)p;
	low_size = LOWTOP;
}

u32 host(u32 a)
{
	a = untag(a);
	return a >= 0x800 && a < low_size ? (u32)low + a : a;
}
u32 guest(u32 a)
{
	return a - (u32)low < low_size ? a - (u32)low : a;
}

static int split(int i, u32 size)       /* piece i becomes two */
{
	if (npiece == cap) {
		struct piece *p = realloc(piece, (size_t)cap * 2 * sizeof *p);
		if (!p)
			return 0;
		piece = p;
		cap *= 2;
	}
	memmove(piece + i + 1, piece + i, (size_t)(npiece - i) * sizeof *piece);
	npiece++;
	piece[i].size = size;
	piece[i + 1].at += size;
	piece[i + 1].size -= size;
	return 1;
}
static void join(int i)                 /* with a free neighbour behind it */
{
	if (i < 0 || i + 1 >= npiece || piece[i].used || piece[i + 1].used)
		return;
	piece[i].size += piece[i + 1].size;
	npiece--;
	memmove(piece + i + 1, piece + i + 2, (size_t)(npiece - i - 1) * sizeof *piece);
}

/* Malloc, Mfree and Mshrink for the program: in its memory, or GEMDOS's own. */
long g_malloc(long n)
{
	if (!ar_lo)
		return __x86_trap1(0x48L, n);
	u32 most = 0, size = ((u32)n + 15) & ~15u;
	for (int i = 0; i < npiece; i++) {
		if (piece[i].used)
			continue;
		if (n != -1 && piece[i].size >= size && size) {
			if (piece[i].size > size && !split(i, size))
				return 0;
			piece[i].used = 1;
			piece[i].owner = cur_bp;
			return (long)piece[i].at;
		}
		if (piece[i].size > most)
			most = piece[i].size;
	}
	return n == -1 ? (long)most : 0;
}
long g_malloc_top(long n)               /* at the end, where an ST has its screen */
{
	u32 size = ((u32)n + 255) & ~255u;
	int i = npiece - 1;
	if (!ar_lo || i < 0 || piece[i].used || piece[i].size <= size || !split(i, piece[i].size - size))
		return g_malloc(n);
	piece[i + 1].used = 1;
	piece[i + 1].owner = 0;                 /* the runner's */
	return (long)piece[i + 1].at;
}
long g_mfree(u32 p)
{
	if (!ar_lo)
		return __x86_trap1(0x49L, (long)p);
	for (int i = 0; i < npiece; i++)
		if (piece[i].at == p && piece[i].used) {
			piece[i].used = 0;
			join(i);
			join(i - 1);
			return 0;
		}
	return -40;
}
void g_mfree_all(u32 bp)
{
	for (int i = 0; ar_lo && i < npiece; i++)
		if (piece[i].used && piece[i].owner == bp) {
			(void)g_mfree(piece[i].at);
			i = -1;                 /* they have moved */
		}
}
long g_mshrink(u32 p, long n)
{
	if (!ar_lo)
		return __x86_trap1(0x4AL, 0L, (long)p, n);
	if (!n)
		return g_mfree(p);
	u32 size = ((u32)n + 15) & ~15u;
	for (int i = 0; i < npiece; i++)
		if (piece[i].at == p && piece[i].used) {
			if (size > piece[i].size)
				return (u32)n <= piece[i].size ? 0 : -67;
			if (size == piece[i].size || !split(i, size))
				return 0;
			piece[i + 1].used = 0;
			join(i + 1);
			return 0;
		}
	return -40;
}
