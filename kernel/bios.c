/* Portable BIOS/XBIOS core: dispatch, system vectors, timer tick.
 * As the Compendium describes them. */
#include <tos/bios.h>
#include <tos/vdi.h>
#include <tos/kprintf.h>
#include <tos/console.h>
#include <tos/keytbl.h>
#include <tos/arch.h>
#include <tos/cookie.h>
#include <tos/disk.h>
#include <tos/cdrom.h>
#include <tos/cdimage.h>
#include <tos/netinfo.h>
#include <tos/volume.h>
#include <tos/panic.h>
#include <tos/fb.h>
#include <tos/sound.h>

extern bool con_tee;
void proc_aesserver(void);              /* gemdos/proc.c */
ULONG trap2_user;                       /* vector 0x122: see trap #2 in arch/pc/cpu.c */

struct sysvars sv;

static UBYTE tc_rot;            /* etv_timer runs on every 4th tick, as in timercint */

/* The system variables at their 68000 addresses, for programs that read
 * them in supervisor mode (Supexec) rather than through Ssystem: _bootdev,
 * _hz_200, _sysbase, _p_cookies and so on. sv stays the kernel's copy; this
 * one is written on every tick, in the CPU's byte order (the programs are
 * x86 too). _vblqueue points at the real queue. What a program may store
 * here and expect to work: conterm, and etv_timer/critic/term (the old way
 * of hooking them, without Setexc); a store elsewhere is overwritten. */
#define LM(type, addr) (*(volatile type *)(uintptr_t)(addr))
extern LONG x86_oshdr68[];              /* aesboot.c: the OS header */
static bool lowmem;
static UBYTE lm_conterm;
static void (*lm_etv[3])(void);

static void lowmem_sync(void)
{
	if (!lowmem) {
		if (!arch_lowmem())
			return;
		for (uintptr_t a = 0x400; a < 0x600; a += 4)
			LM(ULONG, a) = 0;
		lowmem = true;
	} else {
		if (LM(UBYTE, 0x484) != lm_conterm)     /* a program changed conterm */
			sv.conterm = LM(UBYTE, 0x484);
		for (int i = 0; i < 3; i++) {
			void (*f)(void) = (void (*)(void))(uintptr_t)LM(ULONG, 0x400 + 4 * i);
			if (f != lm_etv[i])
				sv.etv[i] = f;
		}
	}
	for (int i = 0; i < 3; i++) {
		lm_etv[i] = sv.etv[i];
		LM(ULONG, 0x400 + 4 * i) = (ULONG)(uintptr_t)sv.etv[i];
	}
	LM(ULONG, 0x42E) = sv.phystop;
	LM(ULONG, 0x432) = sv.membot;
	LM(ULONG, 0x436) = sv.memtop;
	LM(UWORD, 0x442) = sv.timr_ms;
	LM(UWORD, 0x446) = sv.bootdev;
	LM(UWORD, 0x4A6) = sv.nflops;
	LM(WORD, 0x452) = sv.vblsem;
	LM(WORD, 0x454) = 8;                            /* nvbls */
	LM(ULONG, 0x456) = (ULONG)(uintptr_t)sv.vblqueue;
	LM(ULONG, 0x462) = sv.frclock;                  /* _vbclock */
	LM(ULONG, 0x466) = sv.frclock;
	LM(UBYTE, 0x484) = lm_conterm = sv.conterm;
	LM(ULONG, 0x4BA) = sv.hz_200;
	LM(ULONG, 0x4C2) = sv.drvbits;
	LM(ULONG, 0x4F2) = (ULONG)(uintptr_t)x86_oshdr68;
	LM(ULONG, 0x5A0) = (ULONG)(uintptr_t)sv.p_cookies;
}

static void timer_rts(WORD ms)  /* default etv_timer: nothing chained yet */
{
	(void)ms;
}

static void term_rts(void)      /* default etv_term (Pterm calls it first) */
{
}

static void pkt_rts(UBYTE *pkt)
{
	(void)pkt;
}

struct kbdvecs kbdv = { pkt_rts, pkt_rts, pkt_rts, pkt_rts, pkt_rts, pkt_rts, pkt_rts, NULL, NULL };

/* Initmous: type 0 off, 1 relative (the only mode here: the PC mouse and the
 * Alt keys both report motion). The parameter block is the IKBD's; nothing
 * in it applies (y is always down, thresholds are 1). */
static WORD mouse_on;

static LONG x_initmous(WORD type, void *param, kbdvec_fn vec)
{
	(void)param;
	if (type == 1) {
		kbdv.mousevec = vec;
		mouse_on = 1;
		return 1;
	}
	mouse_on = 0;
	return type == 0 ? 1 : 0;
}

/* A move from a back end or the Alt keys, as IKBD relative packets: long
 * moves are cut into steps of at most 127. */
void bios_mouse(int buttons, int dx, int dy)
{
	extern bool raw_mouse(int b, int x, int y) __attribute__((weak));
	UBYTE pkt[3];
	if (raw_mouse && raw_mouse(buttons, dx, dy))
		return;
	if (!mouse_on)
		return;
	do {
		int sx = dx > 127 ? 127 : dx < -128 ? -128 : dx;
		int sy = dy > 127 ? 127 : dy < -128 ? -128 : dy;
		pkt[0] = (UBYTE)(0xF8 | (buttons & 3));
		pkt[1] = (UBYTE)sx;
		pkt[2] = (UBYTE)sy;
		kbdv.mousevec(pkt);
		dx -= sx;
		dy -= sy;
	} while (dx || dy);
}

void bios_init(void)
{
	sv.timr_ms = 20;
	sv.etv[ETV_TIMER] = (void (*)(void))timer_rts;
	sv.etv[ETV_TERM] = term_rts;
	sv.vblsem = 1;
	sv.conterm = 7;
	con_tee = cmdline_has("tee");
	kbd_init(NULL);
	arch_memory();
	cookie_init();
	cookie_add(COOKIE('_', 'A', 'K', 'P'), 0);       /* USA keyboard, English */
	cookie_add(COOKIE('_', 'I', 'D', 'T'), 0x002F);  /* 12 h, MM/DD/YY, '/' */
	arch_cookies();
}

/* After interrupts are on: drivers time out on hz_200. */
void bios_start_disks(void)
{
	arch_disks();
	disk_init();
}

void bios_tick(void)
{
	sv.hz_200++;
	lowmem_sync();
	if (++tc_rot == 4) {
		tc_rot = 0;
		sv.frclock++;
		kbd_tick50();
		snd_tick50();
		vt52_blink();
		if (sv.vblsem > 0) {             /* the VBL queue, as the 68k's vblank */
			sv.vblsem--;
			for (int i = 0; i < 8; i++)
				if (sv.vblqueue[i])
					sv.vblqueue[i]();
			sv.vblsem++;
		}
		((etv_timer_fn)sv.etv[ETV_TIMER])((WORD)sv.timr_ms);
	}
}

/* Setexc(vecnum, vec): vec == -1 only reads. B1 has the system vectors
 * 0x100-0x107 and 34 (trap #2); the other CPU vectors are the back end's
 * business and are refused. */
static LONG b_setexc(LONG num, LONG vec)
{
	num &= 0xffff;
	if (num == 34)                          /* trap #2: a GDOS (vdi/entry.c) */
		return trap2_setvec(vec);
	if (num == 0x122) {                     /* trap #2's AES calls, in the caller's own mode (cpu.c) */
		LONG old = (LONG)trap2_user;
		if (vec != -1) {
			trap2_user = (ULONG)vec;
			proc_aesserver();
		}
		return old;
	}
	if (num < SETEXC_SYSBASE || num >= SETEXC_SYSBASE + ETV_NVEC)
		return -1;
	void (**slot)(void) = &sv.etv[num - SETEXC_SYSBASE];
	LONG old = (LONG)(uintptr_t)*slot;
	if (vec >= 0)                           /* a negative address: only asked */
		*slot = (void (*)(void))(uintptr_t)vec;
	return old;
}

static struct chardev *dev(LONG n)
{
	WORD d = (WORD)n;
	return d >= 0 && d < DEV_NDEV ? &bdev[d] : NULL;
}

LONG bios_dispatch(const LONG *a)
{
	struct chardev *d;

	switch ((WORD)a[0]) {
	case B_BCONSTAT:
		return (d = dev(a[1])) ? d->instat() : 0;
	case B_BCONIN:
		return (d = dev(a[1])) ? d->in() : 0;
	case B_BCONOUT:
		if ((d = dev(a[1])) == NULL)
			return 0;
		d->out((UBYTE)a[2]);
		return -1;
	case B_BCOSTAT:
		return (d = dev(a[1])) ? d->outstat() : 0;
	case B_GETMPB: {
		static struct md themd;
		struct mpb *p = (struct mpb *)(uintptr_t)a[1];
		p->mp_mfl = &themd;
		p->mp_mal = NULL;
		p->mp_rover = NULL;
		themd = (struct md){ NULL, (LONG)sv.membot, (LONG)(sv.memtop - sv.membot), NULL };
		return 0;
	}
	case B_RWABS:
		return b_rwabs((WORD)a[1], (void *)(uintptr_t)a[2], (WORD)a[3], (WORD)a[4], (WORD)a[5],
			       (WORD)a[4] == -1 ? a[6] : 0);
	case B_GETBPB:
		return b_getbpb((WORD)a[1]);
	case B_MEDIACH:
		return b_mediach((WORD)a[1]);
	case B_DRVMAP:
		return b_drvmap();
	case B_KBSHIFT:
		return kbd_shift((WORD)a[1]);
	case B_SETEXC:
		return b_setexc(a[1], a[2]);
	case B_TICKCAL:
		return sv.timr_ms;              /* ms per etv_timer call, as _tickcal */
	default:
		return -32;                     /* EINVFN */
	}
}

static ULONG rnd_seed;

/* the DOS runner's (arch/pc/vmio.c); not in the hosted kernel */
extern bool vmio_xbios(const LONG *a, LONG *r) __attribute__((weak));
extern LONG net_xbios(LONG op, void *p) __attribute__((weak));          /* arch/pc/net/net.c */

LONG xbios_dispatch(const LONG *a)
{
	LONG r;
	if (vmio_xbios && vmio_xbios(a, &r))
		return r;
	if (flop_xbios && flop_xbios(a, &r))
		return r;
	if (snd_xbios(a, &r))
		return r;
	if ((WORD)a[0] == X_VOLUME)
		return vol_xbios(a[1], a[2], a[3]);
	if ((WORD)a[0] == X_NET && net_xbios)
		return net_xbios(a[1], (void *)(uintptr_t)a[2]);
	if ((WORD)a[0] == X_KEYB)
		return kbd_xbios(a[1], a[2], (void *)(uintptr_t)a[3]);
	if ((WORD)a[0] == X_CDIMAGE)
		return cdimage_xbios(a[1], (const char *)(uintptr_t)a[2]);
	if ((WORD)a[0] == X_CDAUDIO)
		return cdaudio_xbios(a[1], (ULONG)a[2], (ULONG)a[3], (ULONG)a[4]);
	switch ((WORD)a[0]) {
	case X_LOG: {
		char s[128];
		const char *from = (const char *)(uintptr_t)a[1];
		int n = 0;
		while (n < (int)sizeof s - 1 && from[n]) {
			s[n] = from[n];
			n++;
		}
		s[n] = 0;
		kprintf("%s\n", s);
		return 0;
	}
	case X_RANDOM:
		/* Same generator as TOS: seed * 3141592621 + 1, 24 bits returned. */
		if (!rnd_seed)
			rnd_seed = sv.hz_200 << 16 | sv.hz_200;
		rnd_seed = rnd_seed * 3141592621u + 1;
		return (LONG)((rnd_seed >> 8) & 0xffffff);
	case X_GETTIME:
		return (LONG)arch_gettime();
	case X_SETTIME:
		arch_settime((ULONG)a[1]);
		return 0;
	case X_IOREC:
		return (WORD)a[1] == 1 ? (LONG)(uintptr_t)kbd_iorec() : 0;   /* 1 = IKBD */
	case X_KEYTBL:
		return (LONG)(uintptr_t)kbd_keytbl(a[1], a[2], a[3]);
	case X_BIOSKEYS:
		kbd_bioskeys();
		return 0;
	case X_CURSCONF: {              /* hide, show; its blinking stays as it is */
		static WORD rate = 30;
		if ((WORD)a[1] == 0 || (WORD)a[1] == 1) {
			vt52_putc(27);
			vt52_putc((WORD)a[1] ? 'e' : 'f');
		} else if ((WORD)a[1] == 4)
			rate = (WORD)a[2];
		else if ((WORD)a[1] == 5)
			return rate;
		return 0;
	}
	case X_KBRATE:
		return kbd_rate((WORD)a[1], (WORD)a[2]);
	case X_INITMOUS:
		return x_initmous((WORD)a[1], (void *)(uintptr_t)a[2], (kbdvec_fn)(uintptr_t)a[3]);
	case X_KBDVBASE:
		return (LONG)(uintptr_t)&kbdv;
	case X_PHYSBASE:                /* the screen, or 0 on a text console */
	case X_LOGBASE:
		return (LONG)(uintptr_t)fb.base;
	case X_VSETRGB:                 /* VsetRGB(index, count, longs 00RRGGBB) */
	case X_VGETRGB:
		fb_rgb_regs((WORD)a[0] == X_VSETRGB, (WORD)a[1], (WORD)a[2],
			    (ULONG *)(uintptr_t)a[3]);
		return 0;
	case X_SUPEXEC: {
		/* The trap runs in ring 0: so does fn, on the trap's stack. */
		LONG (*fn)(void) = (LONG (*)(void))(uintptr_t)a[1];
		return fn();
	}
	default:
		return -32;
	}
}
