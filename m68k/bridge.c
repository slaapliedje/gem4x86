/*
 * The 68k runner's system calls: arguments come off the program's stack as
 * the 68000 pushed them (words and longs, big-endian) and go to the native
 * gates, one 32-bit slot each. Text and file data pass as they are;
 * structures the system fills in are turned big-endian afterwards, and those
 * it reads natively are converted on the way in. A call that hands out
 * kernel memory (Iorec, Keytbl, Getbpb) gives the program a copy.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <osbind.h>
#include <mintbind.h>
#include <mint/ssystem.h>
#include <mint/basepage.h>
#include "run68k.h"

typedef struct { short v; } __attribute__((packed, may_alias)) s16p;
typedef struct { long v; } __attribute__((packed, may_alias)) s32p;

static void out16(u32 a) { if (a) { u16 v = (u16)((s16p *)a)->v; ww(a, v); } }
static void out32(u32 a) { if (a) { u32 v = (u32)((s32p *)a)->v; wl(a, v); } }

/* ---- GEMDOS -------------------------------------------------------------- */

enum { NOPOST, DTAOUT, DFREE, FDATIME, FCNTL, PIPE };
extern long _stksize;

/* Arguments: w a WORD (sign-extended), l a LONG or an address. Anything not
 * listed is EINVFN, as in a GEMDOS that doesn't have it. */
static const struct call { u16 fn; char args[6]; u8 post; } calls[] = {
	{ 0x01, "", 0 }, { 0x02, "w", 0 }, { 0x03, "", 0 }, { 0x04, "w", 0 }, { 0x05, "w", 0 },
	{ 0x06, "w", 0 }, { 0x07, "", 0 }, { 0x08, "", 0 }, { 0x09, "p", 0 }, { 0x0A, "p", 0 },
	{ 0x0B, "", 0 }, { 0x0E, "w", 0 }, { 0x10, "", 0 }, { 0x11, "", 0 }, { 0x12, "", 0 },
	{ 0x13, "", 0 }, { 0x14, "ll", 0 }, { 0x19, "", 0 }, { 0x1A, "p", 0 },
	{ 0x2A, "", 0 }, { 0x2B, "w", 0 }, { 0x2C, "", 0 }, { 0x2D, "w", 0 }, { 0x2F, "", 0 },
	{ 0x36, "pw", DFREE }, { 0x39, "p", 0 }, { 0x3A, "p", 0 }, { 0x3B, "p", 0 },
	{ 0x3C, "pw", 0 }, { 0x3D, "pw", 0 }, { 0x3E, "w", 0 }, { 0x3F, "wlp", 0 },
	{ 0x40, "wlp", 0 }, { 0x41, "p", 0 }, { 0x42, "lww", 0 }, { 0x43, "pww", 0 },
	{ 0x45, "w", 0 }, { 0x46, "ww", 0 }, { 0x47, "pw", 0 },
	
	{ 0x4E, "pw", DTAOUT }, { 0x4F, "", DTAOUT }, { 0x56, "wpp", 0 }, { 0x57, "pww", FDATIME },
	{ 0xFF, "", 0 }, { 0x100, "p", PIPE }, { 0x104, "wlw", FCNTL }, { 0x105, "w", 0 },
	{ 0x106, "w", 0 }, { 0x107, "ww", 0 }, { 0x108, "wlw", 0 }, { 0x109, "", 0 },
	{ 0x10B, "", 0 }, { 0x10C, "", 0 }, { 0x111, "ww", 0 }, { 0x116, "l", 0 }, { 0x117, "l", 0 },
	{ 0x11C, "wl", 0 }, { 0x120, "l", 0 }, { 0x121, "", 0 }, { 0x123, "", 0 },
	{ 0x134, "wll", 0 }, { 0x136, "l", 0 }, { 0x13A, "wwl", 0 }, { 0x13C, "l", 0 },
};

static long trap1v(u32 fn, const long *a)
{
	return __x86_trap1((long)(short)fn, a[0], a[1], a[2], a[3], a[4]);
}

static void on_signal(long sig)
{
	sig_pending |= 1u << (sig & 31);
	m68k_end_timeslice();
}

/* Super: the RTE frame moves to the new supervisor stack. */
static u32 super(u32 stack, u32 frame, int is_super)
{
	u32 sr = rw(frame), pc = rl(frame + 2), fmt = fsize == 8 ? rw(frame + 6) : 0, nsp, ret;

	if (stack == 1)
		return is_super ? 0xFFFFFFFFu : 0;
	if (!is_super) {
		nsp = stack ? stack : REG(USP);
		ret = frame + fsize;              /* the old supervisor stack */
		sr |= 0x2000;
	} else {
		nsp = stack;
		SETREG(USP, frame + fsize);         /* go on on this stack, in user mode */
		ret = 0;
		sr &= ~0x2000u;
	}
	nsp -= fsize;
	ww(nsp, sr);
	wl(nsp + 2, pc);
	if (fsize == 8)
		ww(nsp + 6, fmt);
	SETREG(A7, nsp);
	return ret;
}

static int resident;                    /* the program that has just ended stays: Ptermres */

static u32 pexec(u32 mode, u32 name, u32 tail, u32 env)
{
	long err;
	u32 bp;

	switch (mode) {
	case 0:
		/* An intro or a loader and its game: they have the vectors and the memory in common, as on an ST */
		if (st_rez >= 0 && ar_lo) {
			bp = load_guest((const char *)name, (const char *)tail, (const char *)env, &err);
			if (bp) {
				int code = run_guest(bp);
				if (!resident)
					g_mfree_all(bp), (void)g_mfree(bp);
				resident = 0;
				return (u32)code;
			}
			if (err != -66)
				return (u32)err;
		}
		/* fall through: a process of its own, 68k or native */
	case 100:
		return (u32)__x86_trap1(0x4BL, (long)mode, (long)name, (long)tail, (long)env);
	case 3:
		bp = load_guest((const char *)name, (const char *)tail, (const char *)env, &err);
		return bp ? bp : (u32)err;
	case 5:
	case 7:
		bp = make_basepage((const char *)tail, (const char *)env, &err);
		return bp ? bp : (u32)err;
	case 4:
	case 6: {                               /* in here, while this program waits */
		int code = run_guest(tail);
		if (mode == 6)
			(void)g_mfree(tail);
		return (u32)code & 0xffff;
	}
	}
	return (u32)-32;
}

static u32 fselect(u32 a)
{
	long v[3], *p[3];
	for (int i = 0; i < 3; i++) {
		u32 at = rl(a + 2 + 4 * (u32)i);
		p[i] = at ? &v[i] : 0;
		if (at)
			v[i] = (long)rl(at);
	}
	long r = __x86_trap1(0x11DL, (long)rw(a), (long)p[0], (long)p[1], (long)p[2]);
	for (int i = 0; i < 3; i++)
		if (p[i])
			wl(rl(a + 2 + 4 * (u32)i), v[i]);
	return (u32)r;
}

static u32 pmsg(u32 a)
{
	u32 buf = rl(a + 6);
	struct { long l1, l2; short pid; } m = { (long)rl(buf), (long)rl(buf + 4), (short)rw(buf + 8) };
	long r = __x86_trap1(0x125L, (long)rw(a), (long)rl(a + 2), (long)&m);
	wl(buf, m.l1);
	wl(buf + 4, m.l2);
	ww(buf + 8, m.pid);
	return (u32)r;
}

static u32 sig_install(int sig, u32 h)
{
	if (sig <= 0 || sig >= 32)
		return (u32)-64;                /* ERANGE */
	long r = __x86_trap1(0x112L, (long)sig, h > 1 ? (long)on_signal : (long)h);
	if (r < 0 && r >= -100)
		return (u32)r;
	u32 old = r == (long)on_signal ? sig_handler[sig] : (u32)r;
	sig_handler[sig] = h;
	return old;
}

/* Ssystem on the program's view: its cookies, its variables. */
static u32 ssystem(int mode, u32 a1, u32 a2)
{
	switch (mode) {
	case S_GETCOOKIE:
		for (int i = 0; ; i += 2) {
			u32 id = __builtin_bswap32(sys.jar[i]);
			if (!id)
				return 0xFFFFFFFFu;
			if (id == a1) {
				u32 v = __builtin_bswap32(sys.jar[i + 1]);
				if (!a2)
					return v;
				wl(a2, v);
				return 0;
			}
		}
	case S_GETLVAL:
		return a1 < low_size - 4 ? rl(a1) : (u32)-36;
	case S_GETWVAL:
		return a1 < low_size - 4 ? rw(a1) : (u32)-36;
	case S_GETBVAL:
		return a1 < low_size - 4 ? rb(a1) : (u32)-36;
	case S_SETLVAL:
	case S_SETWVAL:
	case S_SETBVAL:
		if (a1 >= low_size - 4)
			return (u32)-36;
		if (mode == S_SETLVAL) wl(a1, a2);
		else if (mode == S_SETWVAL) ww(a1, a2);
		else wb(a1, a2);
		return 0;
	}
	return (u32)Ssystem(mode, a1, a2);
}

/* Pterm: etv_term first when the program has set it (its own, in low[]). */
static u32 pterm(int code)
{
	u32 term = rl(0x408);
	if (term != SYSADDR(rts)) {
		u32 sp = REG(A7) - 4;
		wl(0x408, SYSADDR(rts));
		wl(sp, SYSADDR(term));          /* E_TERM ends it; the code waits in d7 */
		SETREG(A7, sp);
		SETREG(D7, (short)code);
		SETREG(PC, term);
		return 0;
	}
	guest_exit((int)(short)code);
}

/* The blocks Malloc gave the program. */
static struct block { u32 at, size; } *blocks;
static int nblocks, capblocks;
static struct block *block(u32 p)
{
	for (int i = 0; i < nblocks; i++)
		if (blocks[i].at == p)
			return &blocks[i];
	return NULL;
}
static int blocks_has(u32 p) { return block(p) != NULL; }
static u32 block_size(u32 p) { return block(p)->size; }
static void block_resize(u32 p, u32 size) { block(p)->size = size; }
static void blocks_drop(u32 p) { *block(p) = blocks[--nblocks]; }
static void block_add(u32 p, u32 size)
{
	if (nblocks == capblocks) {
		struct block *b = realloc(blocks, (size_t)(capblocks + 64) * sizeof *b);
		if (!b)
			return;                 /* then its Mfree is an ordinary one */
		blocks = b;
		capblocks += 64;
	}
	blocks[nblocks++] = (struct block){ p, size };
}

/* Programs of the TOS days read a block after giving it back: GFA-BASIC's
 * runtime grows its heap by Mfree or Mshrink, perhaps Malloc, and then a
 * copy from the old place. So the last Mfree or Mshrink of a block Malloc
 * gave waits until the next memory call. (The first Mshrink, of the
 * program's own memory, doesn't: other programs wait for that.) */
static u32 late;
static long late_size;                          /* -1: free it */

static void settle(void)
{
	if (late) {
		if (late_size < 0)
			(void)g_mfree(late);
		else
			(void)g_mshrink(late, late_size);
	}
	late = 0;
}

static long mfree(u32 p)
{
	settle();
	if (!blocks_has(p))
		return g_mfree(p);
	trees_gone(p, block_size(p));
	blocks_drop(p);
	late = p;
	late_size = -1;
	return 0;
}

/* WordPerfect gives back all behind its BSS and keeps the stack Pexec gave
 * it, at the end of what is free now. No harm on an ST, where the next blocks
 * come from the other end; here the page is closed. So that end stays ours. */
#define KEPT_STACK 16384u
static int shrink_under(u32 p, u32 size, u32 sp)
{
	u32 top = rl(p + 4), n = (KEPT_STACK + 4095) & ~4095u;
	static u8 save[KEPT_STACK];

	if (ar_lo || p != cur_bp || sp <= p + size || sp >= top)
		return 0;
	if (top - sp > sizeof save || top - p < size + 2 * n)
		return 1;                       /* no room: keep it all */
	memcpy(save, (char *)sp, top - sp);
	if (__x86_trap1(0x4AL, 0L, (long)p, (long)size))
		return 0;
	/* the rest is the largest free block, most likely: take it but for its end */
	long all = __x86_trap1(0x48L, -1L), rest = 0, end = 0;
	if (all > (long)(2 * n) && (rest = __x86_trap1(0x48L, all - (long)n)) > 0)
		end = __x86_trap1(0x48L, (long)n);
	if (rest > 0)
		(void)__x86_trap1(0x49L, rest);
	if (end <= 0 || sp < (u32)end + 1024 || top > (u32)end + n) {
		static const char m[] = "68k program: its stack went with its memory\r\n";
		if (end > 0)
			(void)__x86_trap1(0x49L, end);
		die(m);
		return 1;
	}
	memcpy((char *)sp, save, top - sp);
	return 1;
}

static long mshrink(u32 p, u32 size, u32 sp)
{
	settle();
	if (shrink_under(p, size, sp))
		return 0;
	if (!blocks_has(p) || !size)
		return g_mshrink(p, (long)size);
	/* Would it do? Growing is refused, and this is how one finds out. */
	if (size > block_size(p))
		return -67;                     /* EGSBF */
	trees_gone(p + size, block_size(p) - size);
	late = p;
	late_size = (long)size;
	block_resize(p, size);
	return 0;
}

static u32 mxalloc(u32 n, long mode)
{
	long r;
	if (n == 0xFFFFFFFFu)
		settle();
	/* ST programs may write past their blocks and never have noticed
	 * (SLIDEANI, 16 KB): room for that behind each */
	if (st_rez >= 0 && n != 0xFFFFFFFFu && mode < 0) {
		r = g_malloc((long)(n + 32768));
		if (r > 0) {
			block_add((u32)r, n);
			return (u32)r;
		}
	}
	r = mode < 0 || ar_lo ? g_malloc((long)n) : __x86_trap1(0x44L, (long)n, mode);
	if (r <= 0 && late) {
		settle();
		r = mode < 0 || ar_lo ? g_malloc((long)n) : __x86_trap1(0x44L, (long)n, mode);
	}
	if (n == 0xFFFFFFFFu) {
		/* Spectrum 512 and 1st Word Plus take all of it, and our AES's file
		 * selector needs some */
		if (r > 0x180000 && !ar_lo)
			r -= 0x100000;
		return (u32)r;
	}
	if (r > 0)
		block_add((u32)r, n);
	return r < 0 ? 0 : (u32)r;
}

u32 do_gemdos(u32 a, u32 frame, int is_super)
{
	u32 fn = rw(a);
	long v[5] = { 0, 0, 0, 0, 0 };

	a += 2;
	switch (fn) {
	case 0x00:
		return pterm(0);
	case 0x20:
		return super(rl(a), frame, is_super);
	case 0x30:
		return (u32)Sversion();
	case 0x44:
		return mxalloc(rl(a), (long)(short)rw(a + 4) & 0xFFFF);
	case 0x48:
		return mxalloc(rl(a), -1);
	case 0x49:
		return (u32)mfree(untag(rl(a)));
	case 0x4A:
		return (u32)mshrink(untag(rl(a + 2)), rl(a + 6), a);
	case 0x31: {                            /* Ptermres: this process keeps all its memory */
		u32 keep = rl(a);
		int code = (short)rw(a + 4);
		(void)g_mshrink(cur_bp, keep < 256 ? 256L : (long)keep);
		if (nested()) {
			resident = 1;
			guest_exit(code & 0xFFFF);
		}
		(void)__x86_trap1(0x31L, _base->p_tlen + _base->p_dlen + _base->p_blen + 256 + _stksize, (long)code);
		return 0;
	}
	case 0x4B:
		settle();
		return pexec(rw(a), host(rl(a + 2)), rw(a) == 4 || rw(a) == 6 ? untag(rl(a + 6)) : host(rl(a + 6)), host(rl(a + 10)));
	case 0x4C:
		return pterm((short)rw(a));
	case 0x112:
		return sig_install((short)rw(a), rl(a + 2));
	case 0x11A:                             /* Psigreturn: the handler already runs outside one */
		return 0;
	case 0x11D:
		return fselect(a);
	case 0x125:
		return pmsg(a);
	case 0x154:
		return ssystem((short)rw(a), rl(a + 2), rl(a + 6));
	}
	if (fn == 1 || fn == 7 || fn == 8)
		key_wait();
	const struct call *c = calls, *end = calls + sizeof calls / sizeof *calls;
	while (c < end && c->fn != fn)
		c++;
	if (c == end)
		return (u32)-32;                /* EINVFN */
	for (int i = 0; c->args[i]; i++) {
		if (c->args[i] == 'w') {
			v[i] = (short)rw(a);
			a += 2;
		} else {
			v[i] = (long)(c->args[i] == 'p' ? host(rl(a)) : untag(rl(a)));
			a += 4;
		}
	}
	if (c->post == FDATIME && v[2]) {       /* setting: the two words, native */
		short t[2] = { (short)rw((u32)v[0]), (short)rw((u32)v[0] + 2) };
		v[0] = (long)t;
		return (u32)trap1v(fn, v);
	}
	/* longs the kernel stores go through aligned ones here: a 68000 program's
	 * need only be at even addresses */
	long bounce[4], user = v[0], arg = v[1];
	int fion = c->post == FCNTL && ((u16)v[2] == 0x4601 || (u16)v[2] == 0x4602);
	if (c->post == DFREE)
		v[0] = (long)bounce;
	else if (fion)
		v[1] = (long)bounce;
	else if (c->post == FCNTL && (u16)v[2] == 0x4604) {     /* FTRUNCATE: the length, as we have it */
		bounce[0] = (long)rl((u32)v[1]);
		v[1] = (long)bounce;
	}
	long r = trap1v(fn, v);
	if (fn == 0x2F)
		return guest((u32)r);
	switch (c->post) {
	case DTAOUT:
		if (r == 0) {
			u32 d = (u32)__x86_trap1(0x2FL);
			out16(d + 22);
			out16(d + 24);
			out32(d + 26);
		}
		break;
	case DFREE:
		if (r == 0)
			for (u32 i = 0; i < 4; i++)
				wl((u32)user + 4 * i, bounce[i]);
		break;
	case FDATIME:
		if (r == 0) {
			out16((u32)v[0]);
			out16((u32)v[0] + 2);
		}
		break;
	case PIPE:
		if (r == 0) {
			out16((u32)v[0]);
			out16((u32)v[0] + 2);
		}
		break;
	case FCNTL:                             /* FIONREAD, FIONWRITE */
		if (r == 0 && fion)
			wl((u32)arg, bounce[0]);
		break;
	}
	return (u32)r;
}

/* ---- BIOS ---------------------------------------------------------------- */

static const u16 *bpbsrc;
static u16 bpbcopy[9];
static long grab_bpb(void)                      /* Supexec: it is the kernel's */
{
	for (int i = 0; i < 9; i++)
		bpbcopy[i] = bpbsrc[i];
	return 0;
}

static u32 getbpb(short dev)
{
	long p = __x86_trap13(7L, (long)dev);
	if (p == 0 || p == -32)
		return 0;
	bpbsrc = (const u16 *)p;
	(void)__x86_trap14(38L, (long)grab_bpb);
	for (int i = 0; i < 9; i++)
		sys.bpb[i] = __builtin_bswap16(bpbcopy[i]);
	return SYSADDR(bpb);
}

u32 do_bios(u32 a)
{
	u32 fn = rw(a);
	a += 2;
	switch (fn) {
	case 0:                                 /* Getmpb: one free block, all of memory */
		if (rl(a)) {
			wl(rl(a), SYSADDR(md));
			wl(rl(a) + 4, 0);
			wl(rl(a) + 8, 0);
		}
		return 0;
	case 2:
		if (rw(a) == 2)
			key_wait();
		/* fall through */
	case 1: case 8: case 9:
		return (u32)__x86_trap13((long)fn, (long)(short)rw(a));
	case 3:
		if (rw(a) == 4) {               /* the keyboard's chip */
			ikbd_byte((u8)rw(a + 2));
			return 0;
		}
		return (u32)__x86_trap13(3L, (long)(short)rw(a), (long)(short)rw(a + 2));
	case 4:                                 /* Rwabs(rw, buf, n, rec, dev[, lrec]) */
		return (u32)__x86_trap13(4L, (long)(short)rw(a), (long)host(rl(a + 2)), (long)(short)rw(a + 6),
		                         (long)(short)rw(a + 8), (long)(short)rw(a + 10),
		                         rw(a + 8) == 0xFFFF ? (long)rl(a + 12) : 0L);
	case 5: {                               /* Setexc: the program's own vectors */
		u32 n = rw(a) & 0x1FF, old = rl(4 * n), new = rl(a + 2);
		if (new != 0xFFFFFFFFu)
			wl(4 * n, new);
		return old;
	}
	case 6:
	case 10:
		return (u32)__x86_trap13((long)fn);
	case 7:
		return getbpb((short)rw(a));
	case 11:
		return (u32)__x86_trap13(11L, (long)(short)rw(a));
	}
	return 0;
}

/* ---- XBIOS --------------------------------------------------------------- */

/* A function this system has no use for answers as if it had worked; one a
 * TOS doesn't know answers with its own number, as TOS does. */
u32 do_xbios(u32 a)
{
	u32 fn = rw(a);
	a += 2;
	switch (fn) {
	case 2:                                 /* Physbase, Logbase, Getrez, Setscreen */
		if (st_rez >= 0)
			return st_phys;
		return (u32)__x86_trap14((long)fn);
	case 3:
		if (st_rez >= 0)
			return rl(0x44E);
		return (u32)__x86_trap14((long)fn);
	case 5:
		st_setscreen(rl(a), rl(a + 4), (short)rw(a + 8));
		return 0;
	case 6:                                 /* Setpalette */
		for (int i = 0; i < 16; i++)
			(void)st_setcolor(i, (int)rw(rl(a) + 2 * (u32)i));
		return 0;
	case 7:
		return st_rez >= 0 ? st_setcolor((short)rw(a), (short)rw(a + 2)) : 0;
	case 17: case 23: case 24:
		return (u32)__x86_trap14((long)fn);
	case 4:                                 /* Getrez: 80 columns, square pixels */
		return st_rez >= 0 ? (u32)st_rez : 2;
	case 14:
		return SYSADDR(iorec);
	case 16: {                              /* Keytbl: our copies; -1 keeps a table */
		for (u32 i = 0; i < 3; i++) {
			u32 t = rl(a + 4 * i);
			if (t != 0xFFFFFFFFu)
				sys.keytab[i] = __builtin_bswap32(t);
		}
		return SYSADDR(keytab);
	}
	case 22:
		return (u32)__x86_trap14(22L, (long)rl(a));
	case 34:
		return kbdv_at;
	case 35:
		return (u32)__x86_trap14(35L, (long)(short)rw(a), (long)(short)rw(a + 2));
	case 37: {                              /* Vsync: the next 50 Hz tick */
		long t = Ssystem(S_GETLVAL, 0x466, 0);
		while (Ssystem(S_GETLVAL, 0x466, 0) == t)
			(void)Syield();
		pump();
		return 0;
	}
	case 33:                                /* Setprt */
	case 0:                                 /* Initmous(type, param, vec) */
		mouse_absolute(rw(a) == 2 ? rl(a + 2) : 0);
		wl(kbdv_at + 16, rw(a) ? rl(a + 6) : SYSADDR(mousedef));
		return 1;
	case 13:                                /* Mfpint(n, vec) */
		wl(4 * (64 + (rw(a) & 15u)), rl(a + 2));
		mfp_enable(rw(a) & 15, 1);
		return 0;
	case 26: case 27:                       /* Jdisint, Jenabint */
		mfp_enable(rw(a) & 15, fn == 27);
		return 0;
	case 28:
		return gi_access(rw(a), rw(a + 2));
	case 29:                                /* Offgibit, Ongibit */
		(void)gi_access(gi_access(0, 14) & rw(a), 0x8E);
		return 0;
	case 30:
		(void)gi_access(gi_access(0, 14) | rw(a), 0x8E);
		return 0;
	case 31:                                /* Xbtimer(timer, control, data, vec) */
		xbtimer((short)rw(a), rw(a + 2), rw(a + 4), rl(a + 6));
		return 0;
	case 32:                                /* Dosound: the list is bytes, the kernel reads it */
		psg_shared = 1;
		return (u32)__x86_trap14(32L, rl(a) == 0xFFFFFFFFu ? -1L : (long)really_at(host(rl(a))));
	case 128: case 129:                     /* the Falcon's sound */
		return snd_there ? (u32)__x86_trap14((long)fn) : fn;
	case 130:
	case 133:
		return snd_there ? (u32)__x86_trap14((long)fn, (long)(short)rw(a), (long)(short)rw(a + 2)) : fn;
	case 131:
		return snd_there ? (u32)__x86_trap14(131L, (long)(short)rw(a), (long)really_at(host(rl(a + 2))), (long)really_at(host(rl(a + 6)))) : fn;
	case 132:                               /* its samples are big-endian */
		return snd_there ? (u32)__x86_trap14(132L, (long)((rw(a) & 3) | 0x100)) : fn;
	case 135:
		if (!snd_there)
			return fn;
		snd_interrupt((short)rw(a), (int)rw(a + 2));
		return (u32)__x86_trap14(135L, (long)(short)rw(a), (long)(short)rw(a + 2));
	case 134: case 136: case 140:
		return snd_there ? (u32)__x86_trap14((long)fn, (long)(short)rw(a)) : fn;
	case 137: case 138:
		return snd_there ? 0 : fn;
	case 139:
		return snd_there ? (u32)__x86_trap14(139L, (long)(short)rw(a), (long)(short)rw(a + 2),
		                                     (long)(short)rw(a + 4), (long)(short)rw(a + 6),
		                                     (long)(short)rw(a + 8)) : fn;
	case 141: {
		long p[4];
		if (!snd_there)
			return fn;
		(void)__x86_trap14(141L, (long)p);
		wl(rl(a), (u32)p[0]);
		wl(rl(a) + 4, (u32)p[1]);
		return 0;
	}
	case 21:                                /* Cursconf: function, rate */
		return (u32)__x86_trap14(21L, (long)(short)rw(a), (long)(short)rw(a + 2));
	case 1: case 12: case 15: case 18: case 20:
	case 25:                                /* Ikbdws(bytes less one, them) */
		for (u32 i = 0; i <= rw(a); i++)
			ikbd_byte((u8)rb(rl(a + 2) + i));
		return 0;
	case 36: case 39:
	case 64:                                /* Blitmode: no blitter */
		return 0;
	case 8: case 9: case 19: {              /* Floprd, Flopwr, Flopver: buf, 0, dev, sector, track, side, count */
		u32 r = (u32)__x86_trap14((long)fn, (long)host(rl(a)), 0L, (long)(short)rw(a + 8), (long)(short)rw(a + 10),
		                          (long)(short)rw(a + 12), (long)(short)rw(a + 14), (long)(short)rw(a + 16));
		if (fn == 19 && rl(a))          /* the list of bad sectors: one or none, and 0 */
			ww(rl(a), *(u16 *)host(rl(a)));
		return r;
	}
	case 10: {                              /* Flopfmt: buf, skew, dev, spt, track, side, interleave, magic, virgin */
		short il = (short)rw(a + 16);
		u32 r = (u32)__x86_trap14(10L, (long)host(rl(a)), 0L, (long)(short)rw(a + 8), (long)(short)rw(a + 10),
		                          (long)(short)rw(a + 12), (long)(short)rw(a + 14), il < 1 ? 1L : (long)il,
		                          (long)rl(a + 18), (long)rw(a + 22));
		if (rl(a))
			ww(rl(a), *(u16 *)host(rl(a)));
		return r;
	}
	case 11:
		return (u32)-2;                 /* EDRVNR: drive not ready */
	}
	return fn;
}

long trap2(long d0, void *pb);          /* mintlib x86/trap.S */

/* ---- what the program sees of the system ---------------------------------- */

static struct { long id, val; } natjar[40];
static short njar;
static u8 *keysrc[3];
static long *natj;

static long grab(void)                          /* Supexec: kernel memory, ring 0 */
{
	long *j = natj;
	for (njar = 0; j && j[0] && njar < 40; j += 2, njar++) {
		natjar[njar].id = j[0];
		natjar[njar].val = j[1];
	}
	for (int t = 0; t < 3; t++)
		if (keysrc[t])
			memcpy(sys.keys[t], keysrc[t], 128);
	return 0;
}

static long grab_keys(void)
{
	u8 **k = (u8 **)__x86_trap14(16L, -1L, -1L, -1L);
	for (int t = 0; t < 3; t++)
		keysrc[t] = k ? k[t] : 0;
	return grab();
}

void cookie_set(u32 id, u32 v)
{
	for (u32 i = 0; i < sizeof sys.jar / 8 && sys.jar[2 * i]; i++)
		if (sys.jar[2 * i] == __builtin_bswap32(id))
			sys.jar[2 * i + 1] = __builtin_bswap32(v);
}

void bridge_init(void)
{
	natj = (long *)Ssystem(S_GETLVAL, 0x5A0, 0);
	(void)__x86_trap14(38L, (long)grab_keys);
	for (int i = 0; i < njar; i++)
		if (natjar[i].id == 0x5F534E44)         /* _SND */
			snd_there = natjar[i].val >> 2 & 1;
	u32 n = 0;
	/* The 68030 and 68882 this is. */
#define COOK(i, v) (sys.jar[2 * n] = __builtin_bswap32((u32)(i)), sys.jar[2 * n + 1] = __builtin_bswap32((u32)(v)), n++)
	COOK(0x5F435055, 30);                   /* _CPU */
	COOK(0x5F465055, 0x00060000);           /* _FPU */
	for (int i = 0; i < njar; i++)
		if (natjar[i].id != 0x5F435055 && natjar[i].id != 0x5F465055 &&
		    natjar[i].id != 0x46534D43 && natjar[i].id != 0x58474453 && natjar[i].id != 0x5F504349)
			COOK(natjar[i].id, natjar[i].val);
	/* FSMC says which outline font GDOS this is (Papyrus asks for it); XGDOS
	 * leaves it off, as the MultiTOS AES changes its text calls when it
	 * is there. Here only the program sees it, and in its own byte
	 * order. XGDS and _PCI are for native programs: they point to native code. */
	if (trap2(-2, NULL) == 0x5F46534DL) {
		static u8 fsmc[8] __attribute__((aligned(4)));
		wl((u32)fsmc, 0x5F535044);      /* '_SPD' */
		ww((u32)fsmc + 4, 0x0500);      /* as XGDOS's own */
		ww((u32)fsmc + 6, 0);
		COOK(0x46534D43, fsmc);
	}
	COOK(0, sizeof sys.jar / 8);

	u32 h = SYSADDR(oshdr);
	ww(h, 0x602E);
	ww(h + 2, 0x0501);                      /* os_version: TOS 5.01 */
	wl(h + 4, SYSADDR(start));              /* reset: ends the program */
	wl(h + 8, h);                           /* os_beg */
	wl(h + 0x18, 0x12222026);               /* os_date, BCD mmddyyyy */
	ww(h + 0x1C, 0);                        /* os_conf: USA, NTSC */
	wl(h + 0x24, LOW_KBSHIFT);
	wl(h + 0x28, LOW_RUN);

	u32 r = SYSADDR(iorec);
	wl(r, SYSADDR(iobuf));
	ww(r + 4, 4);
	for (u32 i = 0; i < 3; i++)
		sys.keytab[i] = __builtin_bswap32(SYSADDR(keys[0]) + 128 * i);
	for (u32 i = 0; i < 11; i++)
		sys.kbdv[i] = __builtin_bswap32(i == 4 ? SYSADDR(mousedef) : SYSADDR(rts));
	kbdv_at = SYSADDR(kbdv);
	wl(SYSADDR(md) + 4, rl(0x432));
	wl(SYSADDR(md) + 8, rl(0x436) - rl(0x432));
}
