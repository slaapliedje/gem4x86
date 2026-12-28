/* BIOS and XBIOS: function numbers, structures and the call gates.
 *
 * x86 gate ABI (Track B decision 4): trap #n becomes `int 0x80+n`
 * (0x81 GEMDOS, 0x82 AES/VDI, 0x8D BIOS, 0x8E XBIOS). The function number and
 * the arguments are ordinary cdecl stack slots, 32 bits each (a WORD argument
 * is promoted), so `bios(fn, a, b)` is a plain C call to a stub that traps.
 * The result comes back in eax. */
#ifndef TOS_BIOS_H
#define TOS_BIOS_H

#include <tos/types.h>

struct cookie;
struct bpb;

#define TRAP_GEMDOS 0x81
#define TRAP_AES    0x82
#define TRAP_BIOS   0x8D
#define TRAP_XBIOS  0x8E

/* BIOS (trap #13) */
enum {
	B_GETMPB = 0, B_BCONSTAT, B_BCONIN, B_BCONOUT, B_RWABS, B_SETEXC,
	B_TICKCAL, B_GETBPB, B_BCOSTAT, B_MEDIACH, B_DRVMAP, B_KBSHIFT,
	B_NFUNCS
};

/* XBIOS (trap #14), the ones B1 implements */
enum {
	X_INITMOUS = 0,
	X_PHYSBASE = 2,
	X_LOGBASE  = 3,
	X_IOREC    = 14,
	X_KEYTBL   = 16,
	X_RANDOM   = 17,
	X_SETTIME  = 22,
	X_GETTIME  = 23,
	X_BIOSKEYS = 24,
	X_KBDVBASE = 34,
	X_CURSCONF = 21,
	X_KBRATE   = 35,
	X_SUPEXEC  = 38,
	X_VSETRGB  = 93,                /* Falcon: set palette registers, 00RRGGBB */
	X_VGETRGB  = 94,
};

/* System vectors reached through Setexc(0x100 + n, ...), as on the Atari. */
#define SETEXC_SYSBASE 0x100
enum { ETV_TIMER = 0, ETV_CRITIC, ETV_TERM, ETV_XTRA3, ETV_XTRA4, ETV_XTRA5, ETV_XTRA6, ETV_XTRA7, ETV_NVEC };

typedef void (*etv_timer_fn)(WORD ms);

/* Atari system variables. On the 68k these sit at fixed addresses 0x400-0x5FF.
 * Here they are one structure in the kernel; page 0 stays free to catch NULL. */
struct sysvars {
	volatile ULONG hz_200;          /* 200 Hz tick counter (0x4BA) */
	UWORD timr_ms;                  /* ms per etv_timer call (0x442), 20 */
	void (*etv[ETV_NVEC])(void);    /* etv_timer, etv_critic, etv_term, ... (0x400) */
	volatile ULONG frclock;         /* 50 Hz count, VBL stand-in (0x466) */
	ULONG phystop;                  /* top of RAM the BIOS manages (0x42E) */
	ULONG membot, memtop;           /* the TPA (0x432, 0x436) */
	struct cookie *p_cookies;       /* the cookie jar (0x5A0) */
	UWORD bootdev;                  /* boot drive (0x446) */
	ULONG drvbits;                  /* _drvbits (0x4C2) */
	UWORD nflops;                   /* floppy drives (0x4A6) */
	WORD vblsem;                    /* > 0: run the VBL queue (0x452) */
	UBYTE conterm;                  /* console bits: 4 bell, 2 repeat, 1 click (0x484) */
	void (*vblqueue[8])(void);      /* the VBL queue, run at 50 Hz (0x456: _vblqueue) */
};

/* Kbdvbase(): the IKBD handlers. On the 68k each gets a0 -> the packet; here
 * the packet pointer is the argument. mousevec gets a 3-byte relative packet:
 * 0xF8 | left << 1 | right, then dx and dy as signed bytes, y down. */
typedef void (*kbdvec_fn)(UBYTE *pkt);
struct kbdvecs {
	kbdvec_fn midivec, vkbderr, vmiderr, statvec, mousevec, clockvec, joyvec;
	void (*midisys)(void), (*ikbdsys)(void);
};
extern struct kbdvecs kbdv;

void bios_mouse(int buttons, int dx, int dy);   /* buttons: bit 1 left, bit 0 right */

/* GEMDOS memory descriptors, as Getmpb fills them in. */
struct md {
	struct md *m_link;
	LONG m_start;                   /* bit 0 set: not ST RAM (alternate RAM) */
	LONG m_length;
	void *m_own;
};
struct mpb {
	struct md *mp_mfl, *mp_mal, *mp_rover;
};
extern struct sysvars sv;

/* Bindings: C stubs that execute the gate (PC) or call the dispatcher (hosted). */
LONG bios(WORD fn, ...);
LONG xbios(WORD fn, ...);

/* Called by the back ends. */
LONG bios_dispatch(const LONG *args);   /* args[0] = function number */
LONG xbios_dispatch(const LONG *args);
void bios_init(void);
void bios_tick(void);                   /* 200 Hz timer interrupt */
void bios_start_disks(void);            /* once interrupts are on */

#define Bconstat(d)         bios(B_BCONSTAT, (WORD)(d))
#define Bconin(d)           bios(B_BCONIN, (WORD)(d))
#define Bconout(d, c)       bios(B_BCONOUT, (WORD)(d), (WORD)(c))
#define Kbshift(m)          bios(B_KBSHIFT, (WORD)(m))
#define Getmpb(p)           bios(B_GETMPB, (struct mpb *)(p))
#define Gettime()           ((ULONG)xbios(X_GETTIME))
#define Settime(t)          xbios(X_SETTIME, (ULONG)(t))
#define Supexec(f)          xbios(X_SUPEXEC, (LONG (*)(void))(f))
#define Rwabs(m, b, c, r, d) bios(B_RWABS, (WORD)(m), (void *)(b), (WORD)(c), (WORD)(r), (WORD)(d))
#define Lrwabs(m, b, c, r, d, l) bios(B_RWABS, (WORD)(m), (void *)(b), (WORD)(c), (WORD)(r), (WORD)(d), (LONG)(l))
#define Getbpb(d)           ((struct bpb *)bios(B_GETBPB, (WORD)(d)))
#define Mediach(d)          bios(B_MEDIACH, (WORD)(d))
#define Drvmap()            bios(B_DRVMAP)
#define Tickcal()           bios(B_TICKCAL)
#define Setexc(n, v)        ((void *)bios(B_SETEXC, (WORD)(n), (void *)(v)))

#endif
