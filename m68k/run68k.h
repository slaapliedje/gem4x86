/* The 68k runner's own interface (run68k.c, bridge.c). */
#ifndef RUN68K_H
#define RUN68K_H

#include "m68k.h"

typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define rb(a)    m68k_read_memory_8(a)
#define rw(a)    m68k_read_memory_16(a)
#define rl(a)    m68k_read_memory_32(a)
#define wb(a, v) m68k_write_memory_8((a), (u32)(v))
#define ww(a, v) m68k_write_memory_16((a), (u32)(v))
#define wl(a, v) m68k_write_memory_32((a), (u32)(v))
#define REG(r)       m68k_get_reg(NULL, M68K_REG_##r)
#define SETREG(r, v) m68k_set_reg(M68K_REG_##r, (u32)(v))

/* Escapes: opcodes 0x71nn, illegal on every 68k. The vector table points at
 * stubs in sys[] made of one of these and an RTE or RTS. 0-63 are the CPU's
 * exception vectors. */
#define ESC        0x7100
#define E_SIGRET   0x40         /* a signal handler returned */
#define E_START    0x41         /* the program's start code returned */
#define E_TERM     0x42         /* etv_term returned */
#define E_CALLRET  0x43         /* a function call_guest called returned */
#define V_TRAP(n)  (32 + (n))

#define LA_NEG 1024
/* sys[]: the runner's memory the program sees, big-endian */
struct sys {
	u16 stub[64][2];        /* the default exception handlers */
	u16 sigret, start, term, callret, rts, critic[4];
	u16 vbl[6];             /* the VBL's: bsr to a routine, rte (run68k.c) */
	u16 mousedef[4], mousehits;             /* mousevec's own: addq.w #1,mousehits; rts */
	u16 lastub[16][2];      /* $A00n; rts: what $A000's a2 points at */
	u32 oshdr[12];          /* the OS header _sysbase points at */
	u32 jar[2 * 48];        /* the cookie jar */
	u16 bpb[9];             /* Getbpb's */
	u16 iorec[7];           /* Iorec's: always empty */
	u8 iobuf[4];
	u32 keytab[3];
	u8 keys[3][128];
	u32 kbdv[11];           /* Kbdvbase's */
	u32 md[4];              /* Getmpb's */
	u32 parent[64];         /* a basepage for p_parent */
	u8 linea[LA_NEG + 128]; /* Line-A's variables, on both sides of its base */
	u32 lafont[4], lafunc[16];
	u32 font[3][22];        /* the system fonts' headers */
	u16 laarr[5][256];      /* CONTRL, INTIN, PTSIN, INTOUT, PTSOUT */
	u32 lapb[5];
	u16 solid, pad;
};
extern struct sys sys;
#define SYSADDR(m) ((u32)&sys.m)
/* which stub a vector has by default; the MFP's (64-79) just return, like 24 */
static inline u32 defstub(u32 v) { return v < 64 ? v : v < 80 ? 24 : 15; }
#define DEFVEC(v) ((v) == 28 ? SYSADDR(vbl) : SYSADDR(stub[0]) + 4 * defstub(v))

extern u8 *low;                        /* the ST's first memory */
extern u32 low_size;                    /* LOWMIN, or LOWTOP for programs with an ST's screen */
void low_grow(void);
#define LOW_RUN     0x7F0       /* os_run and os_kbshift point here */
#define LOW_KBSHIFT 0xE1B

extern u32 cur_bp;              /* the running program's basepage */
extern volatile u32 sig_pending;
extern u32 sig_handler[32];

int run_guest(u32 bp);          /* until its Pterm; returns the code */
void guest_exit(int code) __attribute__((noreturn));
u32 call_guest(u32 fn, u32 arg);       /* fn(arg), in supervisor mode; its d0 */
struct gcall {                          /* the same with registers, or as an interrupt */
	u32 fn, d0, d1, a0, arg;
	int argsize;                    /* 0, 2 or 4 bytes of arg on the stack */
	int vec;                        /* an exception frame: fn ends with rte */
	int ipl;
};
u32 call_regs(const struct gcall *g);
u32 load_guest(const char *path, const char *tail, const char *env, long *err);
u32 make_basepage(const char *tail, const char *env, long *err);
void die(const char *what);

void bridge_init(void);
u32 do_gemdos(u32 args, u32 frame, int super);
u32 do_bios(u32 args);
u32 do_xbios(u32 args);
u32 do_trap2(void);
u32 do_vdi(u32 pb);

/* gem.c: native calls for the others */
extern int screen_planes;
void learn_planes(short handle);
void vdi_native(short *c, short *ii, short *pi, short *io, short *po);
void handle_phys(int op, int nint, short *ii);  /* on the physical workstation */
void aes_native(int op, int nii, int nio, int nai, const short *in, short *out, long addr);
extern int aes_on;              /* between its appl_init and appl_exit */
void trees_gone(u32 from, u32 size);    /* the program gives this memory back */

/* linea.c */
extern int linea_on;
int line_a(int op);              /* 0: no such call */
void linea_mouse(int x, int y, int buttons);
void linea_exit(void);
void linea_ready(void);          /* as after $A000 */
void planes_get(u32 at, int x, int w, int nxwd, int nxpl, int n, u8 *b);
void planes_put(u32 at, int x, int w, int nxwd, int nxpl, int n, const u8 *b);

/* stscreen.c */
int st_shared(void);
void st_give(int page);
void st_take(int quick);
extern int st_rez, st_w, st_h, st_planes, st_timerb_set;
extern u32 st_phys;
extern int vdi_opened;
extern int card;                        /* card.c: 256 colours */
int card_enter(void);
int card_vdi(short *c, const short *in, short *out);
void card_after(const short *c, const short *in, short *out);

extern int st_own;
extern char st_name[16];
void aes_xgem(int op, int nii, int nio, const short *in, short *out, void *a0, void *a1);
void st_pointer(int show);
int st_enter(int rez);
void st_leave(void);
void st_setscreen(u32 log, u32 phys, int rez);
void st_poke(u32 a);
u32 st_counter(u32 a);           /* the video counter's bytes */
u32 st_setcolor(int i, int v);
u32 st_timerb_read(void);
void st_frame(int irqs);
void st_pause(int on);
void st_mouse(int *x, int *y);
int st_scale(int v, int axis, int pos);
int st_unscale(int v, int axis, int pos);
int st_wanted(const char *path);
void cookie_set(u32 id, u32 v);  /* bridge.c */

int st_vdi(const short *c, const short *in, const short *p, u32 gc);     /* stvdi.c */

/* arena.c: the program's memory below 16 MB */
extern u32 ar_lo, ar_hi;
int arena_init(void);
#include <stdlib.h>
void *own_malloc(size_t n);             /* malloc, remembered as the runner's */
void *own_calloc(size_t k, size_t n);
void *own_realloc(void *p, size_t n);
#define malloc own_malloc
#define calloc own_calloc
#define realloc own_realloc
extern int psg_shared;                  /* the kernel writes to the sound chip too */
extern int low_due;                     /* the time has gone on: the clocks in low memory are old */
int nested(void);                       /* does this program run in another one? */
void ikbd_byte(u8 v);                   /* a command for the keyboard's chip */
void keys_drop(void);
extern u32 kbdv_at;                     /* Kbdvbase's table */
#define KBDV(i) rl(kbdv_at + 4 * (u32)(i))
extern u32 fsize;                       /* an exception's frame: 6 bytes on a 68000, 8 on the others */
void g_mfree_all(u32 bp);               /* what the program with this basepage had */
u32 host(u32 a);                        /* a pointer of the program's, for TOS and for us */
u32 guest(u32 a);                       /* and back */
const void *really_at(u32 a);             /* where others find what the program has at a */
u32 untag(u32 a);
long g_malloc(long n);
long g_malloc_top(long n);
long g_mfree(u32 p);
long g_mshrink(u32 p, long n);

/* hooks.c */
extern u8 iop[0x8000];
void interrupt(int vec, int ipl);
int timerb_live(void);
extern u32 vex[4];
int io_there(u32 a);
u32 io_read(u32 a);
void io_write(u32 a, u32 v);
extern int snd_there;                   /* a sound card */
void snd_interrupt(int mfp7, int cause);
u32 gi_access(u32 data, u32 reg);
void mfp_enable(int n, int on);
void mouse_absolute(u32 param);  /* Initmous(2, param, vec); 0: off */
void xbtimer(int t, u32 ctrl, u32 data, u32 vec);
void mouse_now(int *x, int *y, int *b);
int hooks_on(void);
void hooks_reset(void);
void pump(void);                 /* call what is due */
int pump_running(void);          /* the same between two instructions: a vector to take, or 0 */
void nap(void);                  /* 20 ms, then pump */
void key_wait(void);
void aes_wait(int op, const short *in, short *out, short *msg);

struct natfont {                        /* fonts.c: a system font, native */
	short id, point;
	char name[32];
	u16 w[16];                      /* first_ade ... flags; [8] is a cell's width */
	const u16 *dat;
	u16 form_width, form_height;
};
extern const struct natfont font6x6, font8x8, font8x16;

#endif
